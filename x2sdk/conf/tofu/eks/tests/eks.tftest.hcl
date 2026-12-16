# tofu test, from x2sdk/conf/tofu/eks: plans the sample cluster aws-amd64-4p with its bench
# workers on mock providers; nothing is made.  The runs plan the network and the checks
# alone (plan_options target), since the community EKS module plans on no mock.  The
# hosts module's own test checks what it gives an extra host.

mock_provider "aws" {
  mock_data "aws_availability_zones" {
    defaults = { names = ["us-east-1a", "us-east-1b", "us-east-1c"] }
  }
  mock_data "aws_ec2_instance_type" {
    defaults = { supported_architectures = ["x86_64"], maximum_network_interfaces = 4, maximum_ipv4_addresses_per_interface = 30, memory_size = 131072 }
  }
  mock_data "aws_ssm_parameter" {
    defaults = { value = "ami-0123456789abcdef0" }
  }
  mock_data "aws_iam_policy_document" {
    defaults = { json = "{\"Version\":\"2012-10-17\",\"Statement\":[]}" }
  }
  mock_data "aws_partition" {
    defaults = { partition = "aws", dns_suffix = "amazonaws.com" }
  }
  mock_data "aws_caller_identity" {
    defaults = { account_id = "123456789012", arn = "arn:aws:iam::123456789012:user/test" }
  }
}
mock_provider "cloudinit" {}
mock_provider "null" {}
mock_provider "time" {}
mock_provider "tls" {}

variables {
  cluster     = "aws-amd64-4p"
  bench       = "aws-amd64-4p-pub"
  azs         = ["us-east-1b"]
  image       = "123456789012.dkr.ecr.us-east-1.amazonaws.com/x2-server:1.2.3"
  x2tune_ssim = ""
  public_key  = "../tests/id.pub"
  admin_cidr  = "203.0.113.7/32"
}

# 1. Plan the root with the bench file aws-amd64-4p-pub.
# 2. Check that the network holds the cluster's hosts and the workers w1 and w2, only the
#    workers marked extra, each worker with its ctrl and ext ENIs at the bench file's
#    addresses and the bench file's hostsize.
# 3. Check that the hosts the join and the X2Cluster's ENIs read are the cluster's alone.
run "bench" {
  command = plan
  plan_options {
    target = [module.network, terraform_data.check]
  }
  assert {
    condition     = keys(module.network.hosts) == ["h1", "h2", "h3", "h4", "ui1", "w1", "w2"]
    error_message = "The network holds the cluster's hosts and the bench workers."
  }
  assert {
    condition     = [for name, h in module.network.hosts : name if h.extra] == ["w1", "w2"]
    error_message = "The workers alone are extra hosts."
  }
  assert {
    condition = (module.network.hosts.w1.enis.ctrl.address == "10.20.1.21" && module.network.hosts.w1.enis.ext.address == "10.20.2.21"
      && module.network.hosts.w2.enis.ctrl.address == "10.20.1.22" && module.network.hosts.w2.enis.ext.address == "10.20.2.22"
    && module.network.hosts.w1.hostsize == "c8a.4xlarge")
    error_message = "Each worker has its ctrl and ext ENIs at the bench file's addresses, at the bench file's hostsize."
  }
  assert {
    condition     = keys(local.hosts) == ["h1", "h2", "h3", "h4", "ui1"]
    error_message = "The join and the X2Cluster's ENIs (local.hosts) hold the cluster's hosts alone."
  }
}

# 1. Plan the root without a bench.
# 2. Check that the network holds the cluster's hosts alone.
run "nobench" {
  command = plan
  plan_options {
    target = [module.network, terraform_data.check]
  }
  variables {
    bench      = ""
    public_key = ""
  }
  assert {
    condition     = keys(module.network.hosts) == ["h1", "h2", "h3", "h4", "ui1"]
    error_message = "Without a bench the network holds the cluster's hosts alone."
  }
}

# 1. Plan the root with a bench on al2023.
# 2. Check that the plan stops at the check: bench.yml needs ubuntu.
run "bench_al2023" {
  command = plan
  plan_options {
    target = [module.network, terraform_data.check]
  }
  variables {
    os = "al2023"
  }
  expect_failures = [terraform_data.check]
}

# 1. Plan the network of the sample aws-amd64-3az, whose nodes name three zones, with the
#    one AZ that x2sdk-deploy passes from its capacity check.
# 2. Check that the hosts take the file's three zones, each host its node's zone.
run "file_zones" {
  command = plan
  plan_options {
    target = [module.network]
  }
  variables {
    cluster = "aws-amd64-3az"
    bench   = ""
    region  = "us-east-2"
  }
  assert {
    condition     = module.network.azs == tolist(["us-east-2a", "us-east-2b", "us-east-2c"]) && { for h, v in module.network.hosts : h => v.az if h != "ui1" } == { h1 = "us-east-2a", h2 = "us-east-2b", h3 = "us-east-2c" }
    error_message = "The zones the file's nodes name win over azs."
  }
}
