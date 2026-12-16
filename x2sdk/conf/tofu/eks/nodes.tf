# The x2 nodes of the EKS cluster: one instance per host of the cluster file, made by
# ../modules/hosts as the reference root makes it, with its primary interface on the AZ's
# node subnet and the user data of ./join, which joins it as a self-managed node.  The
# bench file's workers and extra hosts, made by the same module call, join nothing.

locals {
  hosts = { for name, h in module.network.hosts : name => h if !h.extra }
  types = toset([for h in local.hosts : h.hostsize])

  # The file's hostsize picks the AMI for the hosts, which share one AMI, as in the
  # reference root.
  arch      = { for t in local.types : t => contains(data.aws_ec2_instance_type.x2[t].supported_architectures, "arm64") ? "arm64" : "amd64" }
  node_arch = local.arch[local.cfg.hostsize]
  ssm_arch  = var.os == "ubuntu" ? local.node_arch : (local.node_arch == "arm64" ? "arm64" : "x86_64")
  ami_id    = var.ami_id != "" ? var.ami_id : nonsensitive(data.aws_ssm_parameter.ami[0].value)
  ami_ssm = (var.os == "ubuntu"
    ? "/aws/service/canonical/ubuntu/eks/24.04/${var.kubernetes_version}/stable/current/${local.ssm_arch}/hvm/ebs-gp3/ami-id"
  : "/aws/service/eks/optimized-ami/${var.kubernetes_version}/amazon-linux-2023/${local.ssm_arch}/standard/recommended/image_id")

  # Pods on the VPC CNI get addresses of the primary ENI only (MAX_ENI=1), so max pods is
  # that ENI's addresses less its own, plus the two host-network pods the formula counts.
  max_pods = { for t in local.types : t => coalesce(var.max_pods, data.aws_ec2_instance_type.x2[t].maximum_ipv4_addresses_per_interface - 1 + 2) }

  # The x2 nodes of each host, x2topo's names <topology>.node-<i> for the file's i-th node.
  x2nodes      = [for i, n in try(local.cfg.nodes, []) : { host = try(tostring(n), try(n.host, n.name)), name = "${local.name}.node-${i}" }]
  host_x2nodes = { for name, h in local.hosts : name => [for n in local.x2nodes : n.name if n.host == name] }

  # The nodes ./join joins: each host with the MACs of its ENIs in device-index order,
  # which its x2 pod takes; a host that runs no x2 node (a ui host) keeps them for its OS,
  # as each bench host (join_plain) does, so its ctrl EIP answers.
  eni_order = { for name, h in module.network.hosts : name => [for e in sort([for net, e in h.enis : format("%02d %s %s", e.device_index, e.mac, e.address)]) : split(" ", e)] }
  own_enis  = { for name, es in local.eni_order : name => [for e in es : { mac = e[1], address = e[2] }] }
  join_nodes = { for name, h in local.hosts : name => {
    host     = name
    max_pods = local.max_pods[h.hostsize]
    x2nodes  = local.host_x2nodes[name]
    x2_macs  = length(local.host_x2nodes[name]) > 0 ? [for e in local.eni_order[name] : e[1]] : []
    own_enis = length(local.host_x2nodes[name]) > 0 ? [] : local.own_enis[name]
  } }
  join_plain = { for name, h in module.network.hosts : name => { own_enis = local.own_enis[name] } if h.extra }

  # Tags of a node instance.
  node_tags = {
    "kubernetes.io/cluster/${local.name}" = "owned"
    "x2.algox2.com/cluster"               = local.name
  }
}

data "aws_ec2_instance_type" "x2" {
  for_each      = local.types
  instance_type = each.value
}

data "aws_ssm_parameter" "ami" {
  count = var.ami_id == "" ? 1 : 0
  name  = local.ami_ssm
}

# The key pair that ssh admits ubuntu's logins with; none without public_key, and SSM's
# shell reaches a node.
resource "aws_key_pair" "x2" {
  count      = var.public_key != "" ? 1 : 0
  key_name   = local.name
  public_key = file(pathexpand(var.public_key))
}

module "join" {
  source                                 = "./join"
  cluster                                = local.name
  os                                     = var.os
  nodes                                  = local.join_nodes
  eks_cluster_name                       = module.eks.cluster_name
  eks_cluster_endpoint                   = module.eks.cluster_endpoint
  eks_cluster_certificate_authority_data = module.eks.cluster_certificate_authority_data
  eks_service_cidr                       = module.eks.cluster_service_cidr
  image                                  = var.image
  x2tune_ssim                            = var.x2tune_ssim
  plain                                  = local.join_plain
}

# The hosts, with no data volumes: kubex2's StorageClass claims EBS CSI volumes at each
# drive's mount.  IMDS hop limit 1: a pod on the pod network gets no IMDSv2 token, so no
# pod (an x2 userproc included) gets the instance role's credentials; hostNetwork pods do.
module "hosts" {
  source                     = "../modules/hosts"
  network                    = module.network
  ami_id                     = local.ami_id
  key_name                   = var.public_key != "" ? aws_key_pair.x2[0].key_name : null
  iam_instance_profile       = aws_iam_instance_profile.node.name
  user_data                  = module.join.user_data
  primary_subnet_ids         = { for az, s in aws_subnet.node : az => s.id }
  primary_security_group_ids = [module.eks.node_security_group_id]
  drives                     = false
  root_gb                    = var.root_gb
  root_encrypted             = true
  imds_hop_limit             = 1
  placement_strategy         = var.placement_strategy
  instance_tags              = merge(local.node_tags, { "x2.algox2.com/os" = var.os })
  depends_on                 = [aws_route_table_association.node]
}
