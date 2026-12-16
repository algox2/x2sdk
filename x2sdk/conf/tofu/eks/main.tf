# The machines of an X2 cluster on Amazon EKS, made from the cluster's file: the reference
# root x2sdk/conf/tofu with an EKS cluster in place of Ansible's hosts.
#
# The file x2sdk/conf/cluster/<cluster>.yaml is the configuration of the cluster, as in the
# reference root: the shared module ../modules/network makes the VPC (the /16 holding the
# ctrl cidr), one subnet per network and AZ, the security groups and one ENI per host and
# network at the file's addresses; ../modules/hosts makes one instance per host with its
# ENIs attached, and an EIP on each ctrl ENI.  kubex2 then runs the nodes on those hosts
# (X2SDK_TARGET=eks of x2sdk-deploy).
#
# This root adds what EKS needs:
# - per node AZ a private node subnet behind one NAT gateway, for each instance's primary
#   interface, its pods and the system nodes, and a public subnet for the NAT gateway and
#   the load balancers.  EKS needs subnets in two AZs, so the node AZs are the hosts' AZs
#   and then the region's, two at least;
# - the EKS cluster (the community EKS module) with its add-ons, a small managed node group
#   for the system pods, and the access entry of the hosts' role (iam.tf);
# - the join of each host as a self-managed node (nodes.tf, module ./join).
#
# A bench file, x2sdk/conf/bench/<bench>.yaml, adds its workers and extra hosts as in the
# reference root: ../modules/network gives them ENIs at the bench file's addresses, and
# ../modules/hosts makes them beside the hosts, at the bench file's hostsize, with the
# hosts' AMI and key.  They join nothing and get no role, and bench.yml prepares them over
# ssh as on the ssh target; destroying them with bench="" leaves the cluster as it was.
#
# The node pod runs with hostNetwork and addresses the x2 ENIs on the host (kubex2's
# spec.network.mode host); the output x2cluster_network is that spec.network.

terraform {
  required_version = ">= 1.8"
  required_providers {
    aws = {
      source  = "hashicorp/aws"
      version = "~> 6.0"
    }
    cloudinit = {
      source  = "hashicorp/cloudinit"
      version = "~> 2.3"
    }
  }
}

provider "aws" {
  region = var.region
  default_tags {
    tags = var.tags
  }
}

locals {
  cluster_file = "${path.module}/../../cluster/${var.cluster}.yaml"
  cfg          = yamldecode(file(local.cluster_file))
  name         = local.cfg.name
  admin_cidrs  = split(",", var.admin_cidr)

  # The hosts' AZs, which ../modules/network picks: the zones the file's nodes name, in
  # the order they first appear, else var.azs, else the region's first AZ.
  azs = module.network.azs

  # The node AZs: the hosts' AZs, then the region's, at least two for EKS.
  node_azs_all = distinct(concat(local.azs, data.aws_availability_zones.available.names))
  node_azs     = slice(local.node_azs_all, 0, max(2, length(local.azs)))

  # The node subnets are /20s from the fifth of the VPC, the public subnets /24s from the
  # seventeenth; the cluster file's networks take low /24s.
  node_subnet   = { for i, az in local.node_azs : az => cidrsubnet(module.network.vpc_cidr, 4, 4 + i) }
  public_subnet = { for i, az in local.node_azs : az => cidrsubnet(module.network.vpc_cidr, 8, 16 + i) }
}

data "aws_availability_zones" "available" {
  state = "available"
}

# The VPC, the subnets of the file's networks, the security groups (the VPC and admin_cidr
# reach every port of ctrl and ext; only int reaches int) and the ENIs of every host.  The
# VPC CNI leaves a no_manage ENI alone.
module "network" {
  source          = "../modules/network"
  cluster_file    = local.cluster_file
  bench_file      = var.bench != "" ? "${path.module}/../../bench/${var.bench}.yaml" : ""
  azs             = var.azs
  primary_network = ""
  admin_cidrs     = local.admin_cidrs
  eni_tags        = { "node.k8s.amazonaws.com/no_manage" = "true" }
}

# The subnets must hold none of the file's networks.  A bench's workers run bench.yml,
# which installs with apt, and Ansible, the gateway tunnel and x2bench reach them and the
# nodes as ubuntu over ssh.
resource "terraform_data" "check" {
  lifecycle {
    precondition {
      condition     = var.bench == "" || (var.os == "ubuntu" && var.public_key != "")
      error_message = "bench=${var.bench} needs os=ubuntu and a public_key: bench.yml prepares the workers with apt, and reaches them and the nodes as ubuntu over ssh."
    }
    precondition {
      condition = alltrue(flatten([for net in ["ctrl", "int", "ext"] : [
        for cidr in concat(values(local.node_subnet), values(local.public_subnet)) :
        !cidrcontains(cidr, cidrhost(local.cfg.networks[net].cidr, 0)) && !cidrcontains(local.cfg.networks[net].cidr, cidrhost(cidr, 0))
      ]]))
      error_message = "A node or public subnet (${jsonencode(merge(local.node_subnet, local.public_subnet))}) overlaps a network of the cluster file."
    }
  }
}

resource "aws_subnet" "public" {
  for_each          = local.public_subnet
  vpc_id            = module.network.vpc_id
  cidr_block        = each.value
  availability_zone = each.key
  tags              = { Name = "${local.name}.public.${each.key}", "kubernetes.io/role/elb" = "1" }
  depends_on        = [terraform_data.check]
}

resource "aws_route_table_association" "public" {
  for_each       = aws_subnet.public
  subnet_id      = each.value.id
  route_table_id = module.network.route_table_id
}

resource "aws_eip" "nat" {
  domain = "vpc"
  tags   = { Name = "${local.name}.nat" }
}

resource "aws_nat_gateway" "x2" {
  allocation_id = aws_eip.nat.id
  subnet_id     = aws_subnet.public[local.node_azs[0]].id
  tags          = { Name = local.name }
  depends_on    = [aws_route_table_association.public]
}

resource "aws_subnet" "node" {
  for_each          = local.node_subnet
  vpc_id            = module.network.vpc_id
  cidr_block        = each.value
  availability_zone = each.key
  tags              = { Name = "${local.name}.node.${each.key}", "kubernetes.io/role/internal-elb" = "1" }
  depends_on        = [terraform_data.check]
}

resource "aws_route_table" "node" {
  vpc_id = module.network.vpc_id
  route {
    cidr_block     = "0.0.0.0/0"
    nat_gateway_id = aws_nat_gateway.x2.id
  }
  tags = { Name = "${local.name}.node" }
}

resource "aws_route_table_association" "node" {
  for_each       = aws_subnet.node
  subnet_id      = each.value.id
  route_table_id = aws_route_table.node.id
}

module "eks" {
  source  = "terraform-aws-modules/eks/aws"
  version = "21.30.2"

  name                                     = local.name
  kubernetes_version                       = var.kubernetes_version
  endpoint_public_access                   = true
  endpoint_public_access_cidrs             = local.admin_cidrs
  enable_cluster_creator_admin_permissions = true
  # The add-ons take their roles by Pod Identity (pod_identity_association) and kubex2
  # makes no AWS call, so the cluster needs no IAM OIDC provider for IRSA.
  enable_irsa = false

  vpc_id = module.network.vpc_id
  # The subnet ids come through the route table associations, so the control plane and
  # the system nodes wait for the node subnets' route to the NAT gateway.  A depends_on
  # on the module would defer every data source in it to the apply, and the module's
  # node group then fails the plan of a new cluster with "Invalid count argument".
  subnet_ids = [for az in local.node_azs : aws_route_table_association.node[az].subnet_id]

  addons = {
    # The VPC CNI keeps to each node's primary ENI (MAX_ENI=1, no warm ENI), so it never
    # attaches an ENI of its own at a device index the x2 ENIs take; prefix delegation
    # gives that one ENI room for the system nodes' pods.  It must be set before any node
    # joins.
    vpc-cni = {
      before_compute = true
      configuration_values = jsonencode({ env = {
        MAX_ENI                  = "1"
        WARM_ENI_TARGET          = "0"
        ENABLE_PREFIX_DELEGATION = "true"
        WARM_PREFIX_TARGET       = "1"
      } })
    }
    eks-pod-identity-agent = { before_compute = true }
    kube-proxy             = {}
    coredns                = {}
    aws-ebs-csi-driver = {
      pod_identity_association = [{
        role_arn        = aws_iam_role.ebs_csi.arn
        service_account = "ebs-csi-controller-sa"
      }]
    }
  }

  # System pods (CoreDNS, the EBS CSI controller, kubex2) run here; the x2 hosts are
  # tainted.
  eks_managed_node_groups = {
    system = {
      ami_type       = "AL2023_x86_64_STANDARD"
      instance_types = [var.system_instance_type]
      subnet_ids     = [for az in local.node_azs : aws_route_table_association.node[az].subnet_id]
      min_size       = var.system_nodes
      max_size       = var.system_nodes + 1
      desired_size   = var.system_nodes
    }
  }

  # The x2 hosts join as self-managed nodes under their own role.
  access_entries = {
    x2_nodes = {
      principal_arn = aws_iam_role.node.arn
      type          = "EC2_LINUX"
    }
  }
}
