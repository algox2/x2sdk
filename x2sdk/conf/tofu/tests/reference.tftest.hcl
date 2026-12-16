# tofu test, from x2sdk/conf/tofu: plans the sample cluster aws-amd64-4p with its bench
# workers on a mock AWS provider; nothing is made.  Every run plans, since an apply would
# run the aws cli that makes the cluster placement group.

mock_provider "aws" {
  mock_data "aws_ec2_instance_type" {
    defaults = { supported_architectures = ["x86_64"], maximum_network_interfaces = 4, memory_size = 131072 }
  }
  mock_data "aws_ami" {
    defaults = { id = "ami-0123456789abcdef0" }
  }
}

variables {
  cluster    = "aws-amd64-4p"
  bench      = "aws-amd64-4p-pub"
  az         = "us-east-1b"
  public_key = "tests/id.pub"
  admin_cidr = "203.0.113.7/32,198.51.100.0/24"
}

# 1. Plan the network module as the root calls it, on the cluster file alone.
# 2. Check that each ext and int address of the file gets one ENI at that address, ctrl
#    none, each network's subnet is the file's cidr, and the VPC and the admin ranges
#    reach every port.
run "network" {
  command = plan
  module {
    source = "./modules/network"
  }
  variables {
    cluster_file = "../cluster/aws-amd64-4p.yaml"
    azs          = ["us-east-1b"]
    admin_cidrs  = ["203.0.113.7/32", "198.51.100.0/24"]
  }
  assert {
    condition = { for k, e in aws_network_interface.x2 : k => e.private_ips } == merge([for h in yamldecode(file("../cluster/aws-amd64-4p.yaml")).hosts : {
      for net in ["ext", "int"] : "${h.name}/${net}" => toset([h[net]]) if lookup(h, net, null) != null
    }]...)
    error_message = "Each ext and int address of the file gets one ENI at that address."
  }
  assert {
    condition     = { for k, s in aws_subnet.x2 : k => s.cidr_block } == { "ctrl/0" = "10.20.1.0/24", "ext/0" = "10.20.2.0/24", "int/0" = "10.20.3.0/24" }
    error_message = "Each network's subnet is the file's cidr."
  }
  assert {
    condition     = one(aws_security_group.x2.ingress).cidr_blocks == tolist(["10.20.0.0/16", "203.0.113.7/32", "198.51.100.0/24"])
    error_message = "The VPC and the admin ranges reach every port."
  }
}

# 1. Plan the root with the bench workers.
# 2. Check that the network holds the cluster's hosts and the workers, each worker on ctrl
#    and ext with its ext ENI at index 1.
run "root" {
  command = plan
  assert {
    condition     = keys(module.network.hosts) == ["h1", "h2", "h3", "h4", "ui1", "w1", "w2"]
    error_message = "The network holds the cluster's hosts and the bench workers."
  }
  assert {
    condition     = keys(module.network.hosts.w1.networks) == ["ctrl", "ext"] && module.network.hosts.w1.enis.ext.address == "10.20.2.21" && module.network.hosts.w1.enis.ext.device_index == 1 && module.network.hosts.w1.hostsize == "c8a.4xlarge"
    error_message = "A worker sits on ctrl and ext at the bench file's addresses, at the bench file's hostsize."
  }
}

# 1. Plan the network and the root's check with the sample aws-amd64-3az, whose nodes name
#    three zones, and the one az that x2sdk-deploy passes from its capacity check.  (The hosts module would refuse too, on its placement group.)
# 2. Check that the root's check stops the plan: Ansible's interfaces hold one AZ alone.
run "several_azs" {
  command = plan
  plan_options {
    target = [module.network, terraform_data.check]
  }
  variables {
    cluster = "aws-amd64-3az"
    bench   = ""
    az      = "us-east-1b"
  }
  expect_failures = [terraform_data.check]
}
