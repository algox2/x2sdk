# The hosts the tests make: a network module's hosts output for a host on three networks
# with two drives and a console host on ctrl and ext.  hosts has the primary on ctrl, as
# the reference root makes it; node_hosts has it on a node subnet, as the EKS root makes
# it, so every network of a host has an ENI, ctrl first.

locals {
  h1 = {
    name     = "h1"
    extra    = false
    az       = "us-east-2a"
    hostsize = "r7a.xlarge"
    memgb    = 32
    root_gb  = null
    drives   = [{ device = "sdf", size_gb = 100 }, { device = "sdg", size_gb = 50 }]
    networks = {
      ctrl = { address = "10.20.1.11", prefix = 24, subnet_id = "subnet-c", subnet_cidr = "10.20.1.0/24", gateway = "10.20.1.1", network_cidr = "10.20.1.0/24" }
      ext  = { address = "10.20.2.11", prefix = 24, subnet_id = "subnet-e", subnet_cidr = "10.20.2.0/24", gateway = "10.20.2.1", network_cidr = "10.20.2.0/24" }
      int  = { address = "10.20.3.11", prefix = 24, subnet_id = "subnet-i", subnet_cidr = "10.20.3.0/24", gateway = "10.20.3.1", network_cidr = "10.20.3.0/24" }
    }
  }
  ui1 = {
    name     = "ui1"
    extra    = false
    az       = "us-east-2a"
    hostsize = "c7a.large"
    memgb    = null
    root_gb  = 40
    drives   = []
    networks = {
      ctrl = { address = "10.20.1.30", prefix = 24, subnet_id = "subnet-c", subnet_cidr = "10.20.1.0/24", gateway = "10.20.1.1", network_cidr = "10.20.1.0/24" }
      ext  = { address = "10.20.2.30", prefix = 24, subnet_id = "subnet-e", subnet_cidr = "10.20.2.0/24", gateway = "10.20.2.1", network_cidr = "10.20.2.0/24" }
    }
  }
}

output "hosts" {
  value = {
    h1 = merge(local.h1, {
      enis = {
        ext = { id = "eni-e1", mac = "02:00:00:00:02:11", address = "10.20.2.11", device_index = 1 }
        int = { id = "eni-i1", mac = "02:00:00:00:03:11", address = "10.20.3.11", device_index = 2 }
      }
    })
    ui1 = merge(local.ui1, {
      enis = {
        ext = { id = "eni-e2", mac = "02:00:00:00:02:30", address = "10.20.2.30", device_index = 1 }
      }
    })
  }
}

output "node_hosts" {
  value = {
    h1 = merge(local.h1, {
      enis = {
        ctrl = { id = "eni-c1", mac = "02:00:00:00:01:11", address = "10.20.1.11", device_index = 1 }
        ext  = { id = "eni-e1", mac = "02:00:00:00:02:11", address = "10.20.2.11", device_index = 2 }
        int  = { id = "eni-i1", mac = "02:00:00:00:03:11", address = "10.20.3.11", device_index = 3 }
      }
    })
    ui1 = merge(local.ui1, {
      enis = {
        ctrl = { id = "eni-c2", mac = "02:00:00:00:01:30", address = "10.20.1.30", device_index = 1 }
        ext  = { id = "eni-e2", mac = "02:00:00:00:02:30", address = "10.20.2.30", device_index = 2 }
      }
    })
  }
}
