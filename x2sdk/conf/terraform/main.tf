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
# A bench file, x2sdk/conf/bench/<bench>.yaml, adds its worker hosts the same way, at
# the bench file's hostsize.  The workers run x2bench beside the cluster and are
# no part of it, so destroying them with bench="" leaves the cluster as it was.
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
  # Every machine, cluster hosts and bench workers, with its instance type: the
  # host's own hostsize, else its file's.
  cluster_host = { for h in local.cfg.hosts : h.name => merge(h, { type = lookup(h, "hostsize", local.cfg.hostsize) }) }
  worker_host  = { for h in local.bench.hosts : h.name => merge(h, { type = lookup(h, "hostsize", local.bench.hostsize) }) if contains(local.bench.workers, h.name) }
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
# checks the cluster's types in such a group before Terraform makes them.
resource "aws_placement_group" "x2" {
  name     = var.cluster
  strategy = "precision-time"
  tags     = { Name = var.cluster }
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
# The address changes when the instance stops or is replaced; the Terraform
# output then gives the new one.
resource "aws_instance" "machine" {
  for_each                    = local.machines
  ami                         = data.aws_ami.ubuntu.id
  instance_type               = each.value.type
  key_name                    = aws_key_pair.x2.key_name
  placement_group             = aws_placement_group.x2.id
  subnet_id                   = aws_subnet.x2["ctrl"].id
  private_ip                  = each.value.ctrl
  associate_public_ip_address = true
  vpc_security_group_ids      = [aws_security_group.x2.id]
  root_block_device {
    volume_size = 20
    volume_type = "gp3"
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
