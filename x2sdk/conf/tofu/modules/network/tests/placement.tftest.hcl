# tofu test, from this module's directory: places the fixture cluster files' hosts in
# AZs and gives them ENIs, with a mock AWS provider; nothing is made.

mock_provider "aws" {}

# 1. Place a one-AZ cluster with a console host, the primary on ctrl.
# 2. Check that every host lies in the one AZ, each network's subnet is its cidr, the
#    console host is on ctrl and ext only, a host takes the file's memgb and the console
#    host, of its own hostsize, its own, the ENIs take ext then int from index 1, and
#    each ENI sits at the file's address, and only an int ENI takes the int group.
run "one_az" {
  command = plan
  override_resource {
    target = aws_security_group.int
    values = { id = "sg-int" }
  }
  override_resource {
    target = aws_security_group.x2
    values = { id = "sg-x2" }
  }
  variables {
    cluster_file = "tests/one-az-console.yaml"
    azs          = ["us-east-2a"]
  }
  assert {
    condition     = local.host_az == { h1 = "us-east-2a", h2 = "us-east-2a", h3 = "us-east-2a", ui1 = "us-east-2a" }
    error_message = "Every host lies in the one AZ."
  }
  assert {
    condition     = aws_subnet.x2["ctrl/0"].cidr_block == "10.20.1.0/24" && local.subnet["ctrl/0"].gateway == "10.20.1.1" && aws_vpc.x2.cidr_block == "10.20.0.0/16"
    error_message = "With one AZ a network's subnet is its cidr, in the /16 of ctrl."
  }
  assert {
    condition     = keys(local.hosts.ui1.networks) == ["ctrl", "ext"]
    error_message = "The console host is on ctrl and ext only."
  }
  assert {
    condition     = local.hosts.h1.memgb == 32 && local.hosts.ui1.memgb == 4
    error_message = "A host takes the file's memgb, and a host of its own hostsize its own memgb."
  }
  assert {
    condition     = { for k, e in local.eni : k => e.device_index } == { "h1/ext" = 1, "h1/int" = 2, "h2/ext" = 1, "h2/int" = 2, "h3/ext" = 1, "h3/int" = 2, "ui1/ext" = 1 }
    error_message = "ctrl, the primary, has no ENI; ext takes index 1 and int 2."
  }
  assert {
    condition     = aws_network_interface.x2["h2/int"].private_ips == toset(["10.20.3.12"]) && aws_network_interface.x2["ui1/ext"].private_ips == toset(["10.20.2.30"])
    error_message = "Each ENI sits at the file's address."
  }
  assert {
    condition     = aws_network_interface.x2["h2/int"].security_groups == toset(["sg-int"]) && aws_network_interface.x2["h2/ext"].security_groups == toset(["sg-x2"]) && one(aws_security_group.int.ingress).self && length(coalesce(one(aws_security_group.int.ingress).cidr_blocks, [])) == 0
    error_message = "An int ENI admits only the int ENIs; an ext ENI takes the group the VPC and the admin ranges reach."
  }
}

# 1. Place the same cluster with the primary on a subnet of the root's.
# 2. Check that every network gets an ENI, in the order ctrl, ext, int from index 1.
run "no_primary" {
  command = plan
  variables {
    cluster_file    = "tests/one-az-console.yaml"
    azs             = ["us-east-2a"]
    primary_network = ""
  }
  assert {
    condition     = { for k, e in local.eni : k => e.device_index if e.host == "h1" || e.host == "ui1" } == { "h1/ctrl" = 1, "h1/ext" = 2, "h1/int" = 3, "ui1/ctrl" = 1, "ui1/ext" = 2 }
    error_message = "Every network gets an ENI, ctrl first."
  }
}

# 1. Place a cluster over three AZs.
# 2. Check that each host lies in the AZ whose subnets hold its addresses, and AZ 1 gets
#    the second /26 of each /24.
run "three_az" {
  command = plan
  variables {
    cluster_file = "tests/three-az.yaml"
    azs          = ["us-east-2a", "us-east-2b", "us-east-2c"]
  }
  assert {
    condition     = local.host_az == { h1 = "us-east-2a", h2 = "us-east-2b", h3 = "us-east-2c" }
    error_message = "Each host lies in the AZ whose subnets hold its addresses."
  }
  assert {
    condition     = aws_subnet.x2["int/1"].cidr_block == "10.20.3.64/26" && aws_subnet.x2["int/1"].availability_zone == "us-east-2b" && local.hosts.h2.networks.int.prefix == 26
    error_message = "AZ 1 gets the second /26 of each /24."
  }
}

# 1. Place a cluster whose node names a zone its host is not in; check that the plan stops.
run "zone_mismatch" {
  command = plan
  variables {
    cluster_file = "tests/bad-zone.yaml"
    azs          = ["us-east-2a", "us-east-2b", "us-east-2c"]
  }
  expect_failures = [terraform_data.check]
}

# 1. Place the three-AZ cluster with no azs given.
# 2. Check that the AZs are the zones the file's nodes name, in their order, and each host
#    lies in its node's zone.
run "file_azs" {
  command = plan
  variables {
    cluster_file = "tests/three-az.yaml"
  }
  assert {
    condition     = output.azs == tolist(["us-east-2a", "us-east-2b", "us-east-2c"]) && local.host_az == { h1 = "us-east-2a", h2 = "us-east-2b", h3 = "us-east-2c" }
    error_message = "The AZs are the zones of the file's nodes, in their order."
  }
}

# 1. Place the three-AZ cluster with azs naming one AZ, as x2sdk-deploy passes the zone of
#    its capacity check.
# 2. Check that the file's zones win, and each host lies in its node's zone.
run "file_azs_win" {
  command = plan
  variables {
    cluster_file = "tests/three-az.yaml"
    azs          = ["us-east-2a"]
  }
  assert {
    condition     = output.azs == tolist(["us-east-2a", "us-east-2b", "us-east-2c"]) && local.host_az == { h1 = "us-east-2a", h2 = "us-east-2b", h3 = "us-east-2c" }
    error_message = "The zones the file's nodes name win over azs."
  }
}

# 1. Add a bench file whose worker is named like a host of the file; check that the plan
#    stops.
run "extra_name" {
  command = plan
  variables {
    cluster_file = "tests/one-az-console.yaml"
    azs          = ["us-east-2a"]
    bench_file   = "tests/clash.bench.yaml"
  }
  expect_failures = [terraform_data.check]
}
