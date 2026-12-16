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
#
# The module modules/network makes the VPC, the subnets, the security groups and
# the ENIs; modules/hosts makes the instances, their placement group and their
# volumes.  The EKS root x2sdk/conf/tofu/eks calls the same two modules.
# moved.tf maps the addresses this config had before the split onto them.

terraform {
  required_version = ">= 1.8"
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
  cfg  = yamldecode(file("${path.module}/../cluster/${var.cluster}.yaml"))
  arch = data.aws_ec2_instance_type.host.supported_architectures[0] == "arm64" ? "arm64" : "amd64"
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

# The key pair that every machine admits ubuntu's logins with.
resource "aws_key_pair" "x2" {
  key_name   = var.cluster
  public_key = file(pathexpand(var.public_key))
  tags       = { Name = var.cluster }
}

# The VPC, the subnets, the security groups and the ext and int ENIs of every machine and
# bench worker; ctrl is each instance's primary interface.  The AZ is the zone the file's
# nodes name, else var.az, else the region's first.
module "network" {
  source       = "./modules/network"
  cluster_file = "${path.module}/../cluster/${var.cluster}.yaml"
  bench_file   = var.bench != "" ? "${path.module}/../bench/${var.bench}.yaml" : ""
  azs          = var.az != "" ? [var.az] : []
  admin_cidrs  = split(",", var.admin_cidr)
}

# Ansible gives each host's int and ext interfaces the network's whole cidr and its first
# address as their router, which holds in one AZ alone, so a file over several AZs stops
# here.
resource "terraform_data" "check" {
  lifecycle {
    precondition {
      condition     = length(module.network.azs) == 1
      error_message = "The ssh target deploys a cluster in one AZ, and ${var.cluster}'s nodes name ${length(module.network.azs)} zones (${join(", ", module.network.azs)}): deploy it with X2SDK_TARGET=eks, the root x2sdk/conf/tofu/eks."
    }
  }
}

# The instances in the precision-time placement group, which capacity.sh checks the
# cluster's types against, with their ENIs and volumes.  ctrl is each instance's primary
# interface (the network module's default primary_network), so it takes the instance's
# public IP and the hosts make no Elastic IP, which the release job's key may not allocate.
module "hosts" {
  source   = "./modules/hosts"
  network  = module.network
  ami_id   = data.aws_ami.ubuntu.id
  key_name = aws_key_pair.x2.key_name
}
