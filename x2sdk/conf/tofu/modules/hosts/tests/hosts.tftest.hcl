# tofu test, from this module's directory: makes the instances, attachments, volumes and
# placement groups of a network module's hosts output with a mock AWS provider; nothing
# is made.

mock_provider "aws" {
  mock_data "aws_ec2_instance_type" {
    defaults = { maximum_network_interfaces = 3, memory_size = 32768 }
  }
  mock_data "aws_region" {
    defaults = { region = "us-east-2" }
  }
}

variables {
  ami_id = "ami-0123456789abcdef0"
  network = {
    name              = "t1"
    primary_network   = "ctrl"
    security_group_id = "sg-x2"
    hosts             = run.fixture.hosts
  }
}

# 1. Load the fixture hosts.
run "fixture" {
  module {
    source = "./tests/fixture"
  }
}

# 1. Make the hosts of the reference root: the primary on ctrl, precision-time placement.
# 2. Check that each instance's primary sits at its ctrl address with a public address, its
#    ENIs attach at their device indexes, each drive gets a volume in the host's AZ, the
#    root takes 20 GB unless the host gives root_gb, and the instances join the cluster
#    group inside the precision-time group.  A plan: an apply would run the aws cli that
#    makes the cluster group.
run "primary_ctrl" {
  command = plan
  assert {
    condition     = aws_instance.x2["h1"].private_ip == "10.20.1.11" && aws_instance.x2["h1"].subnet_id == "subnet-c" && aws_instance.x2["h1"].associate_public_ip_address && aws_instance.x2["h1"].vpc_security_group_ids == toset(["sg-x2"])
    error_message = "The primary sits on ctrl at the host's address, with a public address."
  }
  assert {
    condition     = aws_network_interface_attachment.x2["h1/ext"].device_index == 1 && aws_network_interface_attachment.x2["h1/int"].network_interface_id == "eni-i1" && aws_network_interface_attachment.x2["h1/int"].device_index == 2 && length(aws_network_interface_attachment.x2) == 3
    error_message = "Each ENI attaches at its device index."
  }
  assert {
    condition     = aws_ebs_volume.x2["h1/sdg"].size == 50 && aws_ebs_volume.x2["h1/sdg"].availability_zone == "us-east-2a" && aws_volume_attachment.x2["h1/sdf"].device_name == "/dev/sdf" && length(aws_ebs_volume.x2) == 2
    error_message = "Each drive gets a volume in its host's AZ."
  }
  assert {
    condition     = aws_instance.x2["h1"].root_block_device[0].volume_size == 20 && aws_instance.x2["ui1"].root_block_device[0].volume_size == 40 && aws_instance.x2["ui1"].root_block_device[0].iops == 16000
    error_message = "The root takes root_gb, else 20 GB."
  }
  assert {
    condition     = aws_placement_group.x2[0].strategy == "precision-time" && terraform_data.cluster_pg[0].input.name == "t1-cluster" && terraform_data.cluster_pg[0].input.parent == aws_placement_group.x2[0].placement_group_id
    error_message = "The instances join the cluster group inside the precision-time group."
  }
  assert {
    condition     = length(aws_eip.ctrl) == 0
    error_message = "A ctrl address on the primary takes the instance's public IP, and no EIP."
  }
}

# 1. Make the same hosts with no placement group, so the apply runs no aws cli.
# 2. Check that the hosts output gives each network's MAC and each drive's volume.
run "output" {
  command = apply
  variables {
    placement_strategy = ""
  }
  assert {
    condition     = keys(output.hosts.h1.mac) == ["ctrl", "ext", "int"] && output.hosts.h1.mac.int == "02:00:00:00:03:11" && output.hosts.h1.volume_id.sdf == aws_ebs_volume.x2["h1/sdf"].id && output.hosts.ui1.volume_id == {}
    error_message = "The hosts output gives each network's MAC and each drive's volume."
  }
}

# 1. Make the hosts as the EKS root does: the primary on a node subnet, every network on an
#    ENI, user data, no volumes and no group.
# 2. Check that the primary takes the AZ's node subnet with no fixed or public address,
#    each host's ctrl ENI gets an EIP at its ctrl address, which the hosts output gives as
#    the public address, the user data replaces the instance on change, and nothing else
#    is made.
run "primary_node" {
  command = apply
  override_data {
    target = data.aws_ec2_instance_type.x2
    values = { maximum_network_interfaces = 4, memory_size = 32768 }
  }
  variables {
    network                    = { name = "t1", primary_network = "", security_group_id = "sg-x2", hosts = run.fixture.node_hosts }
    primary_subnet_ids         = { "us-east-2a" = "subnet-node" }
    primary_security_group_ids = ["sg-node"]
    user_data                  = { h1 = "IyEvYmluL3NoCg==" }
    drives                     = false
    placement_strategy         = ""
    imds_hop_limit             = 1
  }
  assert {
    condition     = aws_instance.x2["h1"].subnet_id == "subnet-node" && aws_instance.x2["h1"].vpc_security_group_ids == toset(["sg-node"]) && !aws_instance.x2["h1"].associate_public_ip_address
    error_message = "The primary takes the AZ's node subnet and security groups, with no public address."
  }
  assert {
    condition     = keys(aws_eip.ctrl) == ["h1/ctrl", "ui1/ctrl"] && aws_eip.ctrl["h1/ctrl"].network_interface == "eni-c1" && aws_eip.ctrl["h1/ctrl"].associate_with_private_ip == "10.20.1.11" && aws_eip.ctrl["ui1/ctrl"].network_interface == "eni-c2"
    error_message = "Each host's ctrl ENI gets an EIP at its ctrl address."
  }
  assert {
    condition     = output.hosts.h1.public_ip == aws_eip.ctrl["h1/ctrl"].public_ip && output.hosts.h1.public_ip != aws_instance.x2["h1"].public_ip
    error_message = "The hosts output gives the ctrl EIP as the public address."
  }
  assert {
    condition     = aws_instance.x2["h1"].user_data_replace_on_change && aws_instance.x2["h1"].user_data_base64 == "IyEvYmluL3NoCg==" && aws_instance.x2["h1"].metadata_options[0].http_put_response_hop_limit == 1
    error_message = "The user data and the IMDS hop limit reach the instance."
  }
  assert {
    condition     = length(aws_ebs_volume.x2) == 0 && length(aws_placement_group.x2) == 0 && length(terraform_data.cluster_pg) == 0
    error_message = "No volume and no placement group are made."
  }
  assert {
    condition     = keys(output.hosts.h1.mac) == ["ctrl", "ext", "int", "primary"]
    error_message = "The hosts output names the primary's MAC primary."
  }
}

# 1. Plan the hosts as the EKS root does, with an instance profile and instance tags, and
#    ui1 an extra host, as a bench file's worker is.
# 2. Check that h1 gets the profile and the tags, and the extra host neither.
run "extra_host" {
  command = plan
  override_data {
    target = data.aws_ec2_instance_type.x2
    values = { maximum_network_interfaces = 4, memory_size = 32768 }
  }
  variables {
    network              = { name = "t1", primary_network = "", security_group_id = "sg-x2", hosts = merge(run.fixture.node_hosts, { ui1 = merge(run.fixture.node_hosts.ui1, { extra = true }) }) }
    primary_subnet_ids   = { "us-east-2a" = "subnet-node" }
    iam_instance_profile = "t1-x2-node"
    instance_tags        = { "kubernetes.io/cluster/t1" = "owned" }
    drives               = false
    placement_strategy   = ""
  }
  assert {
    condition     = aws_instance.x2["h1"].iam_instance_profile == "t1-x2-node" && aws_instance.x2["h1"].tags["kubernetes.io/cluster/t1"] == "owned"
    error_message = "A host of the cluster file gets the instance profile and the instance tags."
  }
  assert {
    condition     = aws_instance.x2["ui1"].iam_instance_profile != "t1-x2-node" && !contains(keys(aws_instance.x2["ui1"].tags), "kubernetes.io/cluster/t1") && aws_instance.x2["ui1"].tags["Name"] == "t1.ui1"
    error_message = "An extra host gets no instance profile and no instance tags."
  }
}

# 1. Give a host more ENIs than its type takes; check that the plan stops.
run "too_many_enis" {
  command = plan
  variables {
    network = { name = "t1", primary_network = "ctrl", security_group_id = "sg-x2", hosts = { h1 = merge(run.fixture.hosts.h1, { enis = merge(run.fixture.hosts.h1.enis, { ctrl = { id = "eni-c1", mac = "02:00:00:00:01:11", address = "10.20.1.11", device_index = 3 } }) }) } }
  }
  expect_failures = [aws_instance.x2["h1"]]
}

# 1. Spread the hosts over two AZs in a cluster group; check that the plan stops.
run "group_one_az" {
  command = plan
  variables {
    network            = { name = "t1", primary_network = "ctrl", security_group_id = "sg-x2", hosts = merge(run.fixture.hosts, { ui1 = merge(run.fixture.hosts.ui1, { az = "us-east-2b" }) }) }
    placement_strategy = "cluster"
  }
  expect_failures = [aws_placement_group.x2[0]]
}

# 1. State a memgb past the RAM of the host's type (32768 MiB); check that the plan stops.
run "memgb_above_type" {
  command = plan
  variables {
    network = { name = "t1", primary_network = "ctrl", security_group_id = "sg-x2", hosts = { h1 = merge(run.fixture.hosts.h1, { memgb = 33 }) } }
  }
  expect_failures = [aws_instance.x2["h1"]]
}
