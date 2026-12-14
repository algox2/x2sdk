# The machines of an X2 cluster on AWS, made from the cluster's file.
#
# The file x2sdk/conf/cluster/<cluster>.yaml is the configuration of the cluster:
# x2topo reads it to make the topology, and this config reads it to make the
# machines.  So nothing is generated between the two, and the addresses x2topo
# places the nodes at are the addresses the instances get.
#
# From the file this config takes:
# - networks: one subnet per network (ctrl, int, ext) at the cidr the file gives;
# - hostsize: the EC2 instance type of every host, unless a host states its own
#   hostsize, as a small host for the console does; every type has the arch of
#   the file's hostsize, which picks the AMI;
# - hosts: one instance per host, with an interface on each network the host
#   has an address on, at that address, and one EBS volume per drive.
#
# A bench file, x2sdk/conf/bench/<bench>.yaml, adds its worker hosts and its extra
# hosts the same way, at the bench file's hostsize.  The workers run x2bench
# beside the cluster, an app's own playbook uses the extra hosts, and neither is
# part of the cluster, so destroying them with bench="" leaves the cluster as it
# was.  A host's root volume is its root_gb, 20 GB when absent, at 1000 MB/s.
#
# The deploy adds what the files leave out: a public address on each machine's
# ctrl interface, which is its primary interface.  AWS translates the public
# address to the file's ctrl address, so ssh, Ansible and x2cli reach the
# machine there from outside the VPC, and the machine sees only its private
# address.

terraform {
  required_version = ">= 1.5"
  required_providers {
    aws = {
      source  = "hashicorp/aws"
      version = "~> 6.0"
    }
  }
}

provider "aws" {
  region = var.region
}

locals {
  cfg   = yamldecode(file("${path.module}/../cluster/${var.cluster}.yaml"))
  bench = yamldecode(var.bench != "" ? file("${path.module}/../bench/${var.bench}.yaml") : "{hostsize: '', hosts: [], workers: []}")
  # Every machine, cluster hosts, bench workers and extra hosts, with its instance type: the
  # host's own hostsize, else its file's.
  cluster_host = { for h in local.cfg.hosts : h.name => merge(h, { type = lookup(h, "hostsize", local.cfg.hostsize) }) }
  # The bench file's extra hosts are made like its workers, and x2bench leaves them alone.
  worker_host  = { for h in local.bench.hosts : h.name => merge(h, { type = lookup(h, "hostsize", local.bench.hostsize) }) if contains(concat(local.bench.workers, lookup(local.bench, "extra", [])), h.name) }
  machines     = merge(local.cluster_host, local.worker_host)
  # One entry per machine and secondary network it has an address on, keyed
  # <machine>/<network>.  ctrl is the primary interface and has no entry here.
  device_index = { ext = 1, int = 2 }
  machine_intf = merge([for name, m in local.machines : {
    for net, idx in local.device_index : "${name}/${net}" => {
      machine = name
      net     = net
      ip      = m[net]
      index   = idx
    } if lookup(m, net, null) != null
  }]...)
  # The VPC is the /16 that holds the ctrl subnet; the file's three subnets lie in it.
  ctrl_octets = split(".", split("/", local.cfg.networks.ctrl.cidr)[0])
  vpc_cidr    = "${local.ctrl_octets[0]}.${local.ctrl_octets[1]}.0.0/16"
  # One entry per host and drive, keyed <host>/<device>.  A drive's size is a
  # number of GB followed by G.
  host_drive = merge([for h in local.cfg.hosts : {
    for d in lookup(h, "drives", []) : "${h.name}/${d.device}" => {
      host    = h.name
      device  = d.device
      size_gb = tonumber(trimsuffix(d.size, "G"))
    }
  }]...)
  az   = var.az != "" ? var.az : data.aws_availability_zones.available.names[0]
  arch = data.aws_ec2_instance_type.host.supported_architectures[0] == "arm64" ? "arm64" : "amd64"
}

# A worker that takes a host's name would replace the host in the map of
# machines, so the names are checked before anything is made.
resource "terraform_data" "names" {
  lifecycle {
    precondition {
      condition     = length(setintersection(keys(local.cluster_host), keys(local.worker_host))) == 0
      error_message = "A worker of the bench file has the name of a host of the cluster."
    }
  }
}

data "aws_availability_zones" "available" {
  state = "available"
}

data "aws_ec2_instance_type" "host" {
  instance_type = local.cfg.hostsize
}

data "aws_ami" "ubuntu" {
  most_recent = true
  owners      = ["099720109477"] # Canonical
  filter {
    name   = "name"
    values = ["ubuntu/images/hvm-ssd-gp3/ubuntu-noble-24.04-${local.arch}-server-*"]
  }
}

resource "aws_vpc" "x2" {
  cidr_block           = local.vpc_cidr
  enable_dns_hostnames = true
  tags                 = { Name = var.cluster }
}

resource "aws_internet_gateway" "x2" {
  vpc_id = aws_vpc.x2.id
  tags   = { Name = var.cluster }
}

resource "aws_subnet" "x2" {
  for_each          = local.cfg.networks
  vpc_id            = aws_vpc.x2.id
  cidr_block        = each.value.cidr
  availability_zone = local.az
  tags              = { Name = "${var.cluster}.${each.key}" }
}

resource "aws_route_table" "x2" {
  vpc_id = aws_vpc.x2.id
  route {
    cidr_block = "0.0.0.0/0"
    gateway_id = aws_internet_gateway.x2.id
  }
  tags = { Name = var.cluster }
}

resource "aws_route_table_association" "x2" {
  for_each       = aws_subnet.x2
  subnet_id      = each.value.id
  route_table_id = aws_route_table.x2.id
}

# The VPC and the admin range reach every port of every machine: ssh, the
# gateways and the console that x2ui serves.  Every machine reaches the
# internet.
resource "aws_security_group" "x2" {
  name   = var.cluster
  vpc_id = aws_vpc.x2.id
  ingress {
    from_port   = 0
    to_port     = 0
    protocol    = "-1"
    cidr_blocks = concat([local.vpc_cidr], split(",", var.admin_cidr))
  }
  egress {
    from_port   = 0
    to_port     = 0
    protocol    = "-1"
    cidr_blocks = ["0.0.0.0/0"]
  }
  tags = { Name = var.cluster }
}

# The key pair that every machine admits ubuntu's logins with.
resource "aws_key_pair" "x2" {
  key_name   = var.cluster
  public_key = file(pathexpand(var.public_key))
  tags       = { Name = var.cluster }
}

# Every machine lands on hardware with the AWS PTP reference clock, as the
# fleet's clusters do.  A type without PTP support is refused; capacity.sh
# checks the cluster's types in such a group before OpenTofu makes them.
resource "aws_placement_group" "x2" {
  name     = var.cluster
  strategy = "precision-time"
  tags     = { Name = var.cluster }
}

# A cluster placement group inside the precision-time group, which every
# machine joins: the cluster strategy puts the machines close together on the
# network, which shortens delivery between nodes, and the parent keeps them on
# PTP hardware.  The AWS provider has no parent group on aws_placement_group
# (none up to 6.75), so the aws cli makes and deletes the group.  The destroy
# reads only self, and runs after the instances' destroy, since they name the
# group.  TODO: replace this resource with the provider's attribute once
# aws_placement_group takes a parent group.
resource "terraform_data" "cluster_pg" {
  triggers_replace = aws_placement_group.x2.placement_group_id
  input = {
    name   = "${var.cluster}-cluster"
    tag    = "${var.cluster}.cluster"
    region = var.region
    parent = aws_placement_group.x2.placement_group_id
  }
  provisioner "local-exec" {
    command = <<-EOT
      aws ec2 create-placement-group --region ${self.input.region} --group-name ${self.input.name} \
        --strategy cluster --parent-group-id ${self.input.parent} \
        --tag-specifications 'ResourceType=placement-group,Tags=[{Key=Name,Value=${self.input.tag}}]' > /dev/null
    EOT
  }
  # A terminated instance holds its group for some seconds, so the delete
  # retries; a group already gone counts as deleted, and any other error ends
  # the destroy with the error, so no group outlives the state.
  provisioner "local-exec" {
    when    = destroy
    command = <<-EOT
      for i in $(seq 1 30); do
        out=$(aws ec2 delete-placement-group --region ${self.input.region} --group-name ${self.input.name} 2>&1) && exit 0
        case "$out" in *InvalidPlacementGroup.Unknown*) exit 0;; *InvalidPlacementGroup.InUse*) sleep 5;; *) break;; esac
      done
      echo "$out" >&2
      exit 1
    EOT
  }
}

# The other interfaces of a machine, one per network it has an address on.
resource "aws_network_interface" "data" {
  for_each        = local.machine_intf
  subnet_id       = aws_subnet.x2[each.value.net].id
  private_ips     = [each.value.ip]
  security_groups = [aws_security_group.x2.id]
  tags            = { Name = "${var.cluster}.${each.key}" }
}

# Each machine's instance makes its primary interface on ctrl, at the file's
# address, with a public address that Ansible and x2cli reach the machine at.
# The address changes when the instance stops or is replaced; the OpenTofu
# output then gives the new one.
resource "aws_instance" "machine" {
  for_each                    = local.machines
  ami                         = data.aws_ami.ubuntu.id
  instance_type               = each.value.type
  key_name                    = aws_key_pair.x2.key_name
  placement_group             = terraform_data.cluster_pg.output.name
  subnet_id                   = aws_subnet.x2["ctrl"].id
  private_ip                  = each.value.ctrl
  associate_public_ip_address = true
  vpc_security_group_ids      = [aws_security_group.x2.id]
  root_block_device {
    # a host may state its own root size in GB, root_gb; 20 else.  The root
    # runs at a data volume's throughput; gp3 gives 500 IOPS per GB at most
    volume_size = lookup(each.value, "root_gb", 20)
    volume_type = "gp3"
    throughput  = 1000
    iops        = min(16000, 500 * lookup(each.value, "root_gb", 20))
  }
  tags       = { Name = "${var.cluster}.${each.key}" }
  depends_on = [terraform_data.names, aws_internet_gateway.x2]
  # EC2 checks capacity only when an instance starts, and the provider retries
  # an InsufficientInstanceCapacity start until the timeout.  A short timeout
  # returns the error in minutes; capacity.sh finds a zone that has room.
  timeouts {
    create = "5m"
    update = "5m"
  }
}

resource "aws_network_interface_attachment" "data" {
  for_each             = local.machine_intf
  instance_id          = aws_instance.machine[each.value.machine].id
  network_interface_id = aws_network_interface.data[each.key].id
  device_index         = each.value.index
}

resource "aws_ebs_volume" "data" {
  for_each          = local.host_drive
  availability_zone = local.az
  size              = each.value.size_gb
  type              = "gp3"
  # gp3 gives 125 MB/s and 3000 IOPS unless asked, which caps a commit
  # stream; these are its maximums
  throughput = 1000
  iops       = 16000
  tags       = { Name = "${var.cluster}.${each.key}" }
}

resource "aws_volume_attachment" "data" {
  for_each    = local.host_drive
  device_name = "/dev/${each.value.device}"
  volume_id   = aws_ebs_volume.data[each.key].id
  instance_id = aws_instance.machine[each.value.host].id
}

# The primary interface that each machine's instance made, whose MAC names it
# on the host.
data "aws_network_interface" "ctrl" {
  for_each = local.machines
  id       = aws_instance.machine[each.key].primary_network_interface_id
}
