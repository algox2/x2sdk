# The hosts of an X2 cluster on AWS: one EC2 instance per host of the network module's
# hosts output, its ENIs attached, one EBS volume per drive, in a placement group.
#
# The network module read the cluster file and made the ENIs; this module makes what
# lives and dies with an instance.  An instance's primary interface sits on the network
# module's primary_network, at the host's address there.  With an empty primary_network
# the primary sits on var.primary_subnet_ids (an EKS node subnet), and the host's ctrl
# address is on an ENI.  A root that joins the hosts to something, such as an EKS cluster,
# passes each host's user data, and its instance profile and instance tags go to the hosts
# of the cluster file alone: an extra host (a bench file's worker) is a plain machine
# beside the cluster, which joins nothing and gets no role.
#
# Every host's ctrl address has a public address, which ssh, Ansible, x2cli and a browser
# reach the host at from outside the VPC, from the admin ranges the network module's
# security group admits: the instance's public IP where ctrl is the primary interface
# (associate_public_ip_address), an EIP on the ctrl ENI where it is not (aws_eip.ctrl).
# AWS translates the public address to the private one, and the host sees only its
# private address.

locals {
  name    = var.network.name
  primary = var.network.primary_network
  hosts   = var.network.hosts

  # The ENIs and drives of every host, keyed <host>/<net> and <host>/<device>.
  eni = merge([for name, h in local.hosts : {
    for net, e in h.enis : "${name}/${net}" => merge(e, { host = name, net = net })
  }]...)
  drive = var.drives ? merge([for name, h in local.hosts : {
    for d in h.drives : "${name}/${d.device}" => merge(d, { host = name, az = h.az })
  }]...) : {}

  types     = toset([for h in local.hosts : h.hostsize])
  single_az = length(distinct([for h in local.hosts : h.az])) <= 1
}

data "aws_region" "current" {}

data "aws_ec2_instance_type" "x2" {
  for_each      = local.types
  instance_type = each.value
}

resource "aws_placement_group" "x2" {
  count    = var.placement_strategy != "" ? 1 : 0
  name     = local.name
  strategy = var.placement_strategy
  tags     = merge(var.tags, { Name = local.name })

  lifecycle {
    precondition {
      condition     = local.single_az || !contains(["cluster", "precision-time"], var.placement_strategy)
      error_message = "A ${var.placement_strategy} placement group holds one AZ; the hosts are in several."
    }
  }
}

# With precision-time, every host lands on hardware with the AWS PTP reference clock, and
# joins a cluster placement group inside the precision-time group: the cluster strategy
# puts the hosts close together on the network, which shortens delivery between nodes,
# and the parent keeps them on PTP hardware.  The AWS provider has no parent group on
# aws_placement_group (none up to 6.75), so the aws cli makes and deletes the group.  The
# destroy reads only self, and runs after the instances' destroy, since they name the
# group.  TODO: replace this resource with the provider's attribute once
# aws_placement_group takes a parent group.
resource "terraform_data" "cluster_pg" {
  count            = var.placement_strategy == "precision-time" ? 1 : 0
  triggers_replace = aws_placement_group.x2[0].placement_group_id
  input = {
    name   = "${local.name}-cluster"
    tag    = "${local.name}.cluster"
    region = data.aws_region.current.region
    parent = aws_placement_group.x2[0].placement_group_id
  }
  provisioner "local-exec" {
    command = <<-EOT
      aws ec2 create-placement-group --region ${self.input.region} --group-name ${self.input.name} \
        --strategy cluster --parent-group-id ${self.input.parent} \
        --tag-specifications 'ResourceType=placement-group,Tags=[{Key=Name,Value=${self.input.tag}}]' > /dev/null
    EOT
  }
  # A terminated instance holds its group for some seconds, so the delete retries; a
  # group already gone counts as deleted, and any other error ends the destroy with the
  # error, so no group outlives the state.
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

resource "aws_instance" "x2" {
  for_each                    = local.hosts
  ami                         = var.ami_id
  instance_type               = each.value.hostsize
  key_name                    = var.key_name
  iam_instance_profile        = each.value.extra ? null : var.iam_instance_profile
  placement_group             = var.placement_strategy == "precision-time" ? terraform_data.cluster_pg[0].output.name : (var.placement_strategy != "" ? aws_placement_group.x2[0].id : null)
  subnet_id                   = local.primary != "" ? each.value.networks[local.primary].subnet_id : var.primary_subnet_ids[each.value.az]
  private_ip                  = local.primary != "" ? each.value.networks[local.primary].address : null
  associate_public_ip_address = local.primary != "" ? true : null
  vpc_security_group_ids      = local.primary != "" ? [var.network.security_group_id] : var.primary_security_group_ids
  user_data_base64            = lookup(var.user_data, each.key, null)
  # User data runs at the first boot only, so a change to it replaces the instance; its
  # ENIs and volumes outlive it.
  user_data_replace_on_change = contains(keys(var.user_data), each.key) ? true : null

  dynamic "metadata_options" {
    for_each = var.imds_hop_limit != null ? [1] : []
    content {
      http_endpoint               = "enabled"
      http_tokens                 = "required"
      http_put_response_hop_limit = var.imds_hop_limit
    }
  }

  root_block_device {
    # A host may state its own root size in GB, root_gb.  The root runs at a data
    # volume's throughput; gp3 gives 500 IOPS per GB at most.
    volume_size = coalesce(each.value.root_gb, var.root_gb)
    volume_type = "gp3"
    throughput  = 1000
    iops        = min(16000, 500 * coalesce(each.value.root_gb, var.root_gb))
    encrypted   = var.root_encrypted
  }

  tags = merge(var.tags, each.value.extra ? {} : var.instance_tags, { Name = "${local.name}.${each.key}" })

  lifecycle {
    # A new AMI release replaces no host; replace one on purpose (tofu apply
    # -replace=...), and its ENIs and volumes come back.
    ignore_changes = [ami]

    precondition {
      condition     = local.primary != "" || contains(keys(var.primary_subnet_ids), each.value.az)
      error_message = "primary_subnet_ids has no subnet in ${each.value.az} for host ${each.key}'s primary interface."
    }
    precondition {
      condition     = data.aws_ec2_instance_type.x2[each.value.hostsize].maximum_network_interfaces >= 1 + length(each.value.enis)
      error_message = "${each.value.hostsize} takes ${data.aws_ec2_instance_type.x2[each.value.hostsize].maximum_network_interfaces} network interfaces; host ${each.key} needs the primary and ${length(each.value.enis)} ENIs."
    }
    # x2topo sizes the host's x2 nodes to the memgb the cluster file states, which is
    # GiB, and memory_size is MiB; a memgb past the type's RAM stops the plan, and a
    # host that states no memgb passes.
    precondition {
      condition     = coalesce(try(each.value.memgb, null), 0) * 1024 <= data.aws_ec2_instance_type.x2[each.value.hostsize].memory_size
      error_message = "Host ${each.key} states memgb ${coalesce(try(each.value.memgb, null), 0)}, but ${each.value.hostsize} has ${data.aws_ec2_instance_type.x2[each.value.hostsize].memory_size} MiB; state the type's RAM in GiB beside hostsize in the cluster file."
    }
  }

  # EC2 checks capacity only when an instance starts, and the provider retries an
  # InsufficientInstanceCapacity start until the timeout.  A short timeout returns the
  # error in minutes; capacity.sh finds a zone that has room.
  timeouts {
    create = var.create_timeout
    update = var.create_timeout
  }
}

resource "aws_network_interface_attachment" "x2" {
  for_each             = local.eni
  instance_id          = aws_instance.x2[each.value.host].id
  network_interface_id = each.value.id
  device_index         = each.value.device_index
}

# The public address of a ctrl address on an ENI.  It sits on the ENI, which outlives the
# instance, so a replaced host keeps its public address.
resource "aws_eip" "ctrl" {
  for_each                  = { for k, e in local.eni : k => e if e.net == "ctrl" }
  domain                    = "vpc"
  network_interface         = each.value.id
  associate_with_private_ip = each.value.address
  tags                      = merge(var.tags, { Name = "${local.name}.${each.key}" })
}

resource "aws_ebs_volume" "x2" {
  for_each          = local.drive
  availability_zone = each.value.az
  size              = each.value.size_gb
  type              = "gp3"
  # gp3 gives 125 MB/s and 3000 IOPS unless asked, which caps a commit stream; these are
  # its maximums
  throughput = 1000
  iops       = 16000
  tags       = merge(var.tags, { Name = "${local.name}.${each.key}" })
}

resource "aws_volume_attachment" "x2" {
  for_each    = local.drive
  device_name = "/dev/${each.value.device}"
  volume_id   = aws_ebs_volume.x2[each.key].id
  instance_id = aws_instance.x2[each.value.host].id
}

# The primary interface that each instance made, whose MAC names it on the host.
data "aws_network_interface" "primary" {
  for_each = local.hosts
  id       = aws_instance.x2[each.key].primary_network_interface_id
}
