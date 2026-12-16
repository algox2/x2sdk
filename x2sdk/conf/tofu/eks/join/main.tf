# The user data that joins x2 nodes to an EKS cluster: for each node of var.nodes, an x2
# host of the cluster file, the base64 cloud-init that sets up the host and joins it as a
# self-managed node.  The EKS root passes each host's user data to the hosts module.
#
# On os ubuntu (Canonical's Ubuntu 24.04 EKS AMI, the reference deploy's OS and kernel)
# the script runs the AMI's /etc/eks/bootstrap.sh; on al2023 a nodeadm NodeConfig part
# joins the node after cloud-init.  Both set the labels x2.algox2.com/cluster, /host and
# /netmode=host (the node affinity of kubex2's node pod names all three), the taint x2.algox2.com/dedicated=<cluster>:NoSchedule, and
# maxPods.  Before the join the script:
#
# - writes the rows of var.x2tune_ssim that name its x2 nodes as /etc/x2.d/x2tune.ssim,
#   installs files/x2-host-boot.sh.tftpl as cloud-init's per-boot script and runs it:
#   x2tune from var.image sizes the huge-page pool for those nodes and states the TSC rate;
#   each start of a node pod rewrites that file with the running release's rows, which
#   later boots read;
# - leaves the node's x2 ENIs (x2_macs) to the x2 pod: networkd ignores them by MAC, and
#   their addresses, routes and rules from this first boot go;
# - gives the OS the ENIs of a host that runs no x2 node (own_enis), with a routing table
#   per ENI, as the user data of each host of var.plain does, which joins nothing.
#
# This module calls no AWS API: the root computes maxPods and the MACs.

locals {
  labels = { for name, n in var.nodes : name => merge(var.node_labels, {
    "x2.algox2.com/cluster" = var.cluster
    "x2.algox2.com/host"    = n.host
    "x2.algox2.com/netmode" = "host"
  }) }
  taint = "x2.algox2.com/dedicated=${var.cluster}:NoSchedule"

  kubelet_flags = { for name, n in var.nodes : name => [
    "--node-labels=${join(",", [for k, v in local.labels[name] : "${k}=${v}"])}",
    "--register-with-taints=${local.taint}",
  ] }

  node_config = { for name, n in var.nodes : name => {
    apiVersion = "node.eks.aws/v1alpha1"
    kind       = "NodeConfig"
    spec = {
      cluster = {
        name                 = var.eks_cluster_name
        apiServerEndpoint    = var.eks_cluster_endpoint
        certificateAuthority = var.eks_cluster_certificate_authority_data
        cidr                 = var.eks_service_cidr
      }
      kubelet = {
        config = { maxPods = n.max_pods }
        flags  = local.kubelet_flags[name]
      }
    }
  } }

  # Ubuntu: bootstrap.sh's arguments.  It sizes kubeReserved from the instance type's ENI
  # max pods, so --use-max-pods false and the kubelet flag set max pods as on al2023.  The
  # cluster DNS address is the service cidr's .10, as nodeadm takes it.
  bootstrap = { for name, n in var.nodes : name => join(" ", [
    "/etc/eks/bootstrap.sh", var.eks_cluster_name,
    "--apiserver-endpoint", var.eks_cluster_endpoint,
    "--b64-cluster-ca", var.eks_cluster_certificate_authority_data,
    "--dns-cluster-ip", cidrhost(var.eks_service_cidr, 10),
    "--use-max-pods", "false",
    "--kubelet-extra-args", "'${join(" ", concat(["--max-pods=${n.max_pods}"], local.kubelet_flags[name]))}'",
  ]) }

  # x2tune's -x2node for a node's x2 nodes, an alternation, empty for none; and the rows of
  # var.x2tune_ssim that name one of them, in their order: a row whose key is the x2 node
  # or starts with it and a dot.
  x2node = { for name, n in var.nodes : name => length(n.x2nodes) > 0 ? "(${join("|", n.x2nodes)})" : "" }
  x2tune_rows = [for line in split("\n", var.x2tune_ssim) : {
    line = line
    key  = try(regex("^x2db\\.[a-z0-9]+  [a-z0-9]+:([^ ]+)", line)[0], "")
  }]
  x2tune_ssim = { for name, n in var.nodes : name => join("", [
    for r in local.x2tune_rows : "${r.line}\n" if anytrue([for x in n.x2nodes : r.key == x || startswith(r.key, "${x}.")])
  ]) }

  # The ECR credential provider that the AMI gives its kubelet: Canonical's Ubuntu EKS
  # AMI links it from the snap into bootstrap.sh's image-credential-provider-bin-dir;
  # AL2023 keeps it in nodeadm's directory.
  credential_provider = {
    ubuntu = "/etc/eks/ecr-credential-provider/ecr-credential-provider"
    al2023 = "/etc/eks/image-credential-provider/ecr-credential-provider"
  }[var.os]

  per_boot_script = { for name, n in var.nodes : name => templatefile("${path.module}/files/x2-host-boot.sh.tftpl", {
    image               = var.image
    x2node              = local.x2node[name]
    credential_provider = local.credential_provider
  }) }
}

data "cloudinit_config" "plain" {
  for_each      = var.plain
  gzip          = false
  base64_encode = true

  part {
    content_type = "text/x-shellscript"
    filename     = "x2-plain.sh"
    content      = "#!/usr/bin/env bash\nset -euo pipefail\n${templatefile("${path.module}/files/own-enis.sh.tftpl", { own_enis = each.value.own_enis })}"
  }
}

data "cloudinit_config" "x2" {
  for_each      = var.nodes
  gzip          = false
  base64_encode = true

  dynamic "part" {
    for_each = var.os == "al2023" ? [1] : []
    content {
      content_type = "application/node.eks.aws"
      content      = yamlencode(local.node_config[each.key])
    }
  }

  part {
    content_type = "text/x-shellscript"
    filename     = "x2-host.sh"
    content = templatefile("${path.module}/files/userdata.sh.tftpl", {
      x2tune_ssim     = local.x2tune_ssim[each.key]
      per_boot_script = chomp(local.per_boot_script[each.key])
      x2_macs         = each.value.x2_macs
      own_enis        = templatefile("${path.module}/files/own-enis.sh.tftpl", { own_enis = each.value.own_enis })
      bootstrap       = var.os == "ubuntu" ? local.bootstrap[each.key] : ""
    })
  }
}
