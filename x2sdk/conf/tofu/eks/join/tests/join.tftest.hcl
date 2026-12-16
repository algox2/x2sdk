# tofu test, from this module's directory: renders the join of x2 hosts, the bootstrap.sh
# line on ubuntu (the default) and the NodeConfig on al2023, the x2tune rows and the
# per-boot script that runs x2tune.  The module calls no AWS API, and nothing is made.

variables {
  cluster = "t1"
  image   = "123456789012.dkr.ecr.us-east-2.amazonaws.com/x2-server:1.2.3"
  nodes = {
    h1  = { host = "h1", max_pods = 16, x2nodes = ["t1.node-1"], x2_macs = ["0a:00:00:00:00:01", "0a:00:00:00:00:02", "0a:00:00:00:00:03"] }
    ui1 = { host = "ui1", max_pods = 10, x2nodes = [], x2_macs = ["0a:00:00:00:00:04", "0a:00:00:00:00:05"] }
  }
  x2tune_ssim                            = <<-EOT
    x2db.x2node  x2node:t1.node-1  memmb:8192  hugemb:8192
    x2db.x2node  x2node:t1.node-10  memmb:8192  hugemb:8192
    x2db.nodeintf  nodeintf:t1.node-1.ext-0  addr:10.0.0.11
    x2db.nodeintf  nodeintf:t1.node-10.ext-0  addr:10.0.0.12
    x2db.core  core:t1.node-1.0  cpu:-1
  EOT
  eks_cluster_name                       = "eks1"
  eks_cluster_endpoint                   = "https://example.eks.amazonaws.com"
  eks_cluster_certificate_authority_data = "Q0E="
  eks_service_cidr                       = "172.20.0.0/16"
}

# 1. Join the hosts on al2023.
# 2. Check that each host's per-boot script runs x2tune from the image for its node, the
#    huge pages and the TSC rate alone, restarts a kubelet already up when the pool
#    changed, and holds no shell of its own for either; the user data writes the node's
#    rows, installs the script and runs it, leaves each x2 ENI unmanaged by MAC with
#    flushes that accept an empty table, and the NodeConfig carries the labels, the taint
#    and maxPods with containerd left alone.
run "host" {
  variables {
    os = "al2023"
  }
  assert {
    condition     = strcontains(local.per_boot_script.h1, "\"$image\" x2tune bin/x2tune -tuneparam:'(hugepages|tscfreq)' -in:/etc/x2.d/x2tune.ssim -x2node:'(t1.node-1)'\n") && strcontains(local.per_boot_script.ui1, "-x2node:''\n")
    error_message = "Each host's per-boot script runs x2tune for its node: ${local.per_boot_script.h1}"
  }
  assert {
    condition     = strcontains(local.per_boot_script.h1, "image='123456789012.dkr.ecr.us-east-2.amazonaws.com/x2-server:1.2.3'\n") && strcontains(local.per_boot_script.h1, "ctr -n k8s.io run --rm --privileged --user 0") && strcontains(local.per_boot_script.h1, "systemctl try-restart kubelet.service snap.kubelet-eks.daemon.service")
    error_message = "The per-boot script runs the image's x2tune privileged as root, and restarts a kubelet already up when the pool changed."
  }
  assert {
    condition     = !strcontains(local.per_boot_script.h1, "journalctl") && !strcontains(local.per_boot_script.h1, "> /proc/sys/vm/nr_hugepages") && !strcontains(local.per_boot_script.h1, "tscfreq_khz.new")
    error_message = "The per-boot script leaves the TSC rate and the pool to x2tune."
  }
  assert {
    condition     = strcontains(local.per_boot_script.h1, "ecr-credential-provider") && !strcontains(local.per_boot_script.h1, "--user AWS") && !strcontains(local.per_boot_script.h1, "--creds")
    error_message = "An ECR pull takes its token through a hosts.toml, never a command line."
  }
  assert {
    condition     = strcontains(local.per_boot_script.h1, "\n            '/etc/eks/image-credential-provider/ecr-credential-provider' |\n")
    error_message = "On al2023 the pull runs the AMI's provider in nodeadm's directory."
  }
  assert {
    condition     = strcontains(base64decode(output.user_data.h1), "install -D -m 0644 /dev/stdin /etc/x2.d/x2tune.ssim <<'X2TUNE'\nx2db.x2node  x2node:t1.node-1  memmb:8192  hugemb:8192\nx2db.nodeintf  nodeintf:t1.node-1.ext-0  addr:10.0.0.11\nx2db.core  core:t1.node-1.0  cpu:-1\nX2TUNE\n") && strcontains(base64decode(output.user_data.ui1), "<<'X2TUNE'\nX2TUNE\n")
    error_message = "User data writes the rows of each node's x2 nodes, in order, and no row of t1.node-10."
  }
  assert {
    condition     = strcontains(base64decode(output.user_data.h1), "install -D -m 0755 /dev/stdin /var/lib/cloud/scripts/per-boot/x2-host <<'X2HOST'\n#!/bin/sh\n") && strcontains(base64decode(output.user_data.h1), "\nX2HOST\n/var/lib/cloud/scripts/per-boot/x2-host\n")
    error_message = "User data installs the per-boot script and runs it once."
  }
  assert {
    condition     = length(split("> /etc/systemd/network/05-x2-eni", base64decode(output.user_data.h1))) == 4 && strcontains(base64decode(output.user_data.h1), "Unmanaged=yes\\n' 0a:00:00:00:00:01 > /etc/systemd/network/05-x2-eni1.network") && !strcontains(base64decode(output.user_data.h1), "systemctl enable")
    error_message = "User data leaves each x2 ENI unmanaged by the OS, by MAC, and installs no unit."
  }
  assert {
    condition     = strcontains(base64decode(output.user_data.h1), "ip route flush dev \"$dev\" table all 2>/dev/null || true\n")
    error_message = "The flushes accept an empty table."
  }
  assert {
    condition = local.node_config.h1.spec.kubelet.flags == [
      "--node-labels=x2.algox2.com/cluster=t1,x2.algox2.com/host=h1,x2.algox2.com/netmode=host",
      "--register-with-taints=x2.algox2.com/dedicated=t1:NoSchedule",
    ]
    error_message = "h1's kubelet labels and taint: ${jsonencode(local.node_config.h1.spec.kubelet.flags)}"
  }
  assert {
    condition     = local.node_config.h1.spec.kubelet.config.maxPods == 16 && !can(local.node_config.h1.spec.containerd)
    error_message = "maxPods is the node's; the NodeConfig leaves containerd alone."
  }
  assert {
    condition     = strcontains(base64decode(output.user_data.h1), "node.eks.aws") && !strcontains(base64decode(output.user_data.h1), "/etc/eks/bootstrap.sh")
    error_message = "AL2023 user data carries the NodeConfig and no bootstrap.sh."
  }
}

# 1. Join the hosts with no os.
# 2. Check that os defaults to ubuntu, the user data runs bootstrap.sh with the labels,
#    taint and maxPods as kubelet flags, carries no NodeConfig, leaves containerd alone,
#    and the per-boot script pulls with the Ubuntu AMI's ECR credential provider.
run "ubuntu" {
  assert {
    condition     = local.bootstrap.h1 == "/etc/eks/bootstrap.sh eks1 --apiserver-endpoint https://example.eks.amazonaws.com --b64-cluster-ca Q0E= --dns-cluster-ip 172.20.0.10 --use-max-pods false --kubelet-extra-args '--max-pods=16 --node-labels=x2.algox2.com/cluster=t1,x2.algox2.com/host=h1,x2.algox2.com/netmode=host --register-with-taints=x2.algox2.com/dedicated=t1:NoSchedule'"
    error_message = "h1's bootstrap.sh line: ${local.bootstrap.h1}"
  }
  assert {
    condition     = var.os == "ubuntu" && strcontains(base64decode(output.user_data.h1), "/etc/eks/bootstrap.sh eks1") && !strcontains(base64decode(output.user_data.h1), "node.eks.aws")
    error_message = "Ubuntu user data runs bootstrap.sh and carries no NodeConfig."
  }
  assert {
    condition     = !strcontains(base64decode(output.user_data.h1), "/etc/containerd/config.toml")
    error_message = "Ubuntu user data leaves containerd alone."
  }
  assert {
    condition     = strcontains(local.per_boot_script.h1, "\n            '/etc/eks/ecr-credential-provider/ecr-credential-provider' |\n") && !strcontains(local.per_boot_script.h1, "image-credential-provider")
    error_message = "On ubuntu the pull runs the provider that bootstrap.sh gives the kubelet, the snap's link: ${local.per_boot_script.h1}"
  }
}

# 1. Join one host that runs two x2 nodes.
# 2. Check that its per-boot script runs x2tune for both and its user data gets all five
#    rows.
run "two_nodes" {
  variables {
    nodes = { h1 = { host = "h1", max_pods = 16, x2nodes = ["t1.node-1", "t1.node-10"], x2_macs = ["0a:00:00:00:00:01"] } }
  }
  assert {
    condition     = strcontains(local.per_boot_script.h1, "-x2node:'(t1.node-1|t1.node-10)'\n") && length(split("\n", local.x2tune_ssim.h1)) == 6
    error_message = "A host of two x2 nodes tunes for both and gets all five rows: ${local.x2tune_ssim.h1}"
  }
}

# 1. Join a ui host, which runs no x2 node, and render a plain host (a bench worker).
# 2. Check that each gives its OS its ENIs, DHCP with a routing table per ENI and a rule
#    from its address, that the ui host still joins and leaves no ENI unmanaged, and that
#    the plain host joins nothing and runs no x2tune; an x2 host keeps no ENI.
run "own_enis" {
  variables {
    nodes = {
      h1  = { host = "h1", max_pods = 16, x2nodes = ["t1.node-1"], x2_macs = ["0a:00:00:00:00:01"] }
      ui1 = { host = "ui1", max_pods = 10, x2nodes = [], x2_macs = [], own_enis = [{ mac = "0a:00:00:00:00:04", address = "10.0.1.30" }, { mac = "0a:00:00:00:00:05", address = "10.0.2.30" }] }
    }
    plain = { w1 = { own_enis = [{ mac = "0a:00:00:00:00:06", address = "10.0.1.21" }] } }
  }
  assert {
    condition     = strcontains(base64decode(output.user_data.ui1), "' 0a:00:00:00:00:04 101 10.0.1.30 101 > /etc/systemd/network/05-x2-own1.network\n") && strcontains(base64decode(output.user_data.ui1), "' 0a:00:00:00:00:05 102 10.0.2.30 102 > /etc/systemd/network/05-x2-own2.network\nnetworkctl reload\n") && strcontains(base64decode(output.user_data.ui1), "[DHCPv4]\\nRouteTable=%s\\n\\n[RoutingPolicyRule]\\nFrom=%s/32\\nTable=%s\\n") && !strcontains(base64decode(output.user_data.ui1), "Unmanaged=yes") && strcontains(base64decode(output.user_data.ui1), "/etc/eks/bootstrap.sh eks1")
    error_message = "A ui host gives its OS its ENIs, each with its own table, and joins: ${base64decode(output.user_data.ui1)}"
  }
  assert {
    condition     = strcontains(base64decode(output.user_data.w1), "' 0a:00:00:00:00:06 101 10.0.1.21 101 > /etc/systemd/network/05-x2-own1.network\n") && !strcontains(base64decode(output.user_data.w1), "bootstrap.sh") && !strcontains(base64decode(output.user_data.w1), "x2tune")
    error_message = "A plain host gives its OS its ENIs and joins nothing: ${base64decode(output.user_data.w1)}"
  }
  assert {
    condition     = !strcontains(base64decode(output.user_data.h1), "05-x2-own") && strcontains(base64decode(output.user_data.h1), "Unmanaged=yes")
    error_message = "An x2 host leaves its ENIs to its x2 pod."
  }
}
