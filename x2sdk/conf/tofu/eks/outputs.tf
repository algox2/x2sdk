# What the deploy needs beyond the files: the EKS cluster's name, the hosts' public
# addresses and MACs as the reference root gives them, and kubex2's spec.network for the
# X2Cluster.

output "eks_cluster_name" {
  description = "Name of the EKS cluster"
  value       = module.eks.cluster_name
}

output "kubeconfig_command" {
  description = "Writes a kubeconfig entry for the cluster"
  value       = "aws eks update-kubeconfig --region ${var.region} --name ${module.eks.cluster_name}"
}

output "machines" {
  description = "Each host and worker: its instance id, the public address of its ctrl address and the MAC of each interface"
  value = { for name, h in module.hosts.hosts : name => {
    instance_id = h.instance_id
    public_ip   = h.public_ip
    mac         = h.mac
  } }
}

output "x2cluster_network" {
  description = "spec.network of the X2Cluster for these nodes, as YAML"
  value       = yamlencode(merge(local.network_spec, local.enis_spec))
}

locals {
  # One AZ: each network's cidr is its subnet, and the nodes have no zone.
  network_spec = {
    mode = "host"
    mtu  = var.mtu
    subnets = [for i, az in local.azs : {
      zone = az
      ctrl = module.network.subnets["ctrl/${i}"].cidr
      int  = module.network.subnets["int/${i}"].cidr
      ext  = module.network.subnets["ext/${i}"].cidr
    } if length(local.azs) > 1]
  }
  # Each host's x2 ENIs by MAC: kubex2 finds them by it.  An ENI outlives its instance, so
  # these change only when an ENI is made again.
  enis_spec = {
    enis = [for name, h in local.hosts : merge({ host = name }, { for net, e in h.enis : net => e.mac })]
  }
}
