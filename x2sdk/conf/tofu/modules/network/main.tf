# The network of an X2 cluster on AWS, from the cluster file: the VPC, one subnet per
# network and AZ, the security groups, and the ENIs of every host at the file's addresses.
#
# The cluster file x2sdk/conf/cluster/<cluster>.yaml gives each network ctrl, int and ext a
# cidr, and each host an address on the networks it is on.  The VPC is the /16 that holds
# the ctrl cidr.  With one AZ a network's subnet is its cidr.  With several, the cidr is a
# supernet: AZ number i (its place in local.azs) gets cidrsubnet(cidr, az_newbits, i), and
# a host lies in the AZ whose subnets hold its addresses.  The AZs are the zones the file's
# nodes name, else var.azs, else the region's first AZ; a node's zone, when given, must
# name its host's AZ.
#
# var.primary_network names the network the instance's primary interface sits on, which
# the hosts module makes with the instance: ctrl in the reference root, where ssh reaches
# a host at its ctrl address.  Empty puts the primary on a subnet the root makes (an EKS
# node subnet), and every network of a host gets an ENI.  The ENIs outlive the instance,
# so a replaced instance gets the same addresses and MACs back.
#
# A bench file (var.bench_file) adds its workers and extra hosts, each at its own hostsize
# or the bench file's.  This module hands each host, with its AZ, addresses, subnets and
# ENIs, to the hosts module, so the files are read in one place.

data "aws_availability_zones" "available" {
  state = "available"
}

locals {
  cfg  = yamldecode(file(var.cluster_file))
  name = local.cfg.name

  # The bench file's workers and extra hosts, each with its own hostsize or the bench
  # file's.  x2bench leaves the extra hosts alone.
  bench       = yamldecode(var.bench_file != "" ? file(var.bench_file) : "{hostsize: '', hosts: [], workers: []}")
  bench_hosts = [for h in local.bench.hosts : merge(h, { hostsize = lookup(h, "hostsize", local.bench.hostsize) }) if contains(concat(local.bench.workers, lookup(local.bench, "extra", [])), h.name)]

  # The hosts' AZs: the zones the file's nodes name, in the order they first appear, else
  # var.azs, else the region's first AZ.  The file's zones win, since each node's zone must
  # be its host's AZ.
  node_zones = distinct([for n in try(local.cfg.nodes, []) : try(tostring(n.zone), "")])
  file_azs   = [for z in local.node_zones : z if z != ""]
  azs        = length(local.file_azs) > 0 ? local.file_azs : (length(var.azs) > 0 ? var.azs : [data.aws_availability_zones.available.names[0]])

  # The networks, in the order of their ENIs' device indexes on a host: a host's ENIs take
  # indexes 1, 2, ... in this order, skipping the primary network and the networks it has
  # no address on.
  net_order = ["ctrl", "ext", "int"]
  networks  = { for n in local.net_order : n => local.cfg.networks[n].cidr if can(local.cfg.networks[n].cidr) }

  # The VPC is the /16 that holds the ctrl network; the file's networks lie in it.
  ctrl_octets = split(".", split("/", local.cfg.networks.ctrl.cidr)[0])
  vpc_cidr    = "${local.ctrl_octets[0]}.${local.ctrl_octets[1]}.0.0/16"

  # With n AZs each network splits into 2^ceil(log2(n)) equal subnets; one AZ keeps the
  # whole cidr.
  nazs       = length(local.azs)
  az_newbits = var.az_newbits != null ? var.az_newbits : (local.nazs <= 1 ? 0 : ceil(log(local.nazs, 2)))

  # One subnet per network and AZ, keyed <net>/<i>, i the AZ's place in local.azs, which
  # also picks the subnet's cidr.  AWS takes the subnet's first four addresses and its
  # last; the gateway is the first plus one.
  subnet = merge([for net, cidr in local.networks : {
    for i, az in local.azs : "${net}/${i}" => {
      net     = net
      az      = az
      cidr    = cidrsubnet(cidr, local.az_newbits, i)
      gateway = cidrhost(cidrsubnet(cidr, local.az_newbits, i), 1)
      network = cidr
      name    = local.nazs == 1 ? "${local.name}.${net}" : "${local.name}.${net}.${az}"
    }
  }]...)
  az_index = { for i, az in local.azs : az => i }

  # Every host: the file's, each with its own hostsize or the file's, then the bench file's.
  # A host's memgb is its RAM in GiB, as x2topo reads it: a host that states its own
  # hostsize takes only its own memgb, any other its own or the file's; null when none.
  cluster_host = { for h in local.cfg.hosts : h.name => merge(h, {
    hostsize = lookup(h, "hostsize", local.cfg.hostsize)
    memgb    = lookup(h, "hostsize", null) != null ? lookup(h, "memgb", null) : lookup(h, "memgb", lookup(local.cfg, "memgb", null))
  }) }
  extra_host   = { for h in local.bench_hosts : h.name => h }
  host_cfg     = merge(local.cluster_host, local.extra_host)

  # Each host's networks: those it has an address on.
  host_nets = { for name, h in local.host_cfg : name => {
    for net in local.net_order : net => h[net] if lookup(h, net, null) != null && contains(keys(local.networks), net)
  } }

  # The AZs whose subnets hold each address of a host; exactly one is right.  A host with
  # none is left out of the hosts output, and the check below stops the plan.
  host_az_candidates = { for name, nets in local.host_nets : name => distinct(flatten([
    for net, addr in nets : [for i, az in local.azs : az if cidrcontains(local.subnet["${net}/${i}"].cidr, addr)]
  ])) }
  host_az = { for name, c in local.host_az_candidates : name => try(c[0], "") }

  # The file's nodes, each a host name or a map with host (or name) and an optional zone.
  nodes = [for n in try(local.cfg.nodes, []) : {
    host = try(tostring(n), try(n.host, n.name))
    zone = try(tostring(n.zone), "")
  }]

  # Addresses AWS keeps for itself in a subnet: the first four and the last.
  reserved = { for k, s in local.subnet : k => concat([for i in range(4) : cidrhost(s.cidr, i)], [cidrhost(s.cidr, -1)]) }

  # One ENI per host and network other than the primary, keyed <host>/<net>.
  eni = merge([for name, nets in local.host_nets : {
    for i, net in [for n in local.net_order : n if contains(keys(nets), n) && n != var.primary_network] : "${name}/${net}" => {
      host         = name
      net          = net
      address      = nets[net]
      subnet       = "${net}/${local.az_index[local.host_az[name]]}"
      device_index = i + 1
    }
  } if local.host_az[name] != ""]...)

  hosts = { for name, nets in local.host_nets : name => {
    name     = name
    extra    = contains(keys(local.extra_host), name)
    az       = local.host_az[name]
    hostsize = local.host_cfg[name].hostsize
    memgb    = lookup(local.host_cfg[name], "memgb", null)
    root_gb  = lookup(local.host_cfg[name], "root_gb", null)
    drives = [for d in lookup(local.host_cfg[name], "drives", []) : {
      device  = d.device
      size_gb = tonumber(trimsuffix(d.size, "G"))
    }]
    networks = { for net, addr in nets : net => {
      address      = addr
      prefix       = tonumber(split("/", local.subnet["${net}/${local.az_index[local.host_az[name]]}"].cidr)[1])
      subnet_id    = aws_subnet.x2["${net}/${local.az_index[local.host_az[name]]}"].id
      subnet_cidr  = local.subnet["${net}/${local.az_index[local.host_az[name]]}"].cidr
      gateway      = local.subnet["${net}/${local.az_index[local.host_az[name]]}"].gateway
      network_cidr = local.networks[net]
    } }
    enis = { for k, e in local.eni : e.net => {
      id           = aws_network_interface.x2[k].id
      mac          = aws_network_interface.x2[k].mac_address
      address      = e.address
      device_index = e.device_index
    } if e.host == name }
  } if local.host_az[name] != "" }
}

# The files are checked before anything is made: every network has a cidr, no extra host
# takes a name of the file's, every address of a host lies in one AZ's subnets and is none
# that AWS keeps, and each node's zone is its host's AZ.
resource "terraform_data" "check" {
  lifecycle {
    precondition {
      condition     = local.nazs >= 1 && pow(2, local.az_newbits) >= local.nazs
      error_message = "azs needs at least one AZ, and az_newbits must split each network into at least as many subnets as there are AZs."
    }
    precondition {
      condition     = alltrue([for n in local.net_order : contains(keys(local.networks), n)])
      error_message = "The cluster file must give networks ctrl, int and ext each a cidr."
    }
    precondition {
      condition     = length(setintersection(keys(local.cluster_host), keys(local.extra_host))) == 0
      error_message = "An extra host (a worker of the bench file) has the name of a host of the cluster."
    }
    precondition {
      condition     = alltrue([for name, nets in local.host_nets : var.primary_network == "" || contains(keys(nets), var.primary_network)])
      error_message = "Every host needs an address on ${var.primary_network}, the network of its primary interface."
    }
    precondition {
      condition     = alltrue([for name, c in local.host_az_candidates : length(c) == 1])
      error_message = "Each host's addresses must all lie in the subnets of one AZ: ${jsonencode({ for name, c in local.host_az_candidates : name => c if length(c) != 1 })}"
    }
    precondition {
      condition = alltrue(flatten([for name, nets in local.host_nets : [
        for net, addr in nets : alltrue([for i, az in local.azs : !contains(local.reserved["${net}/${i}"], addr)])
      ]]))
      error_message = "A host address is one of the five that AWS keeps in its subnet (the first four and the last)."
    }
    precondition {
      condition     = alltrue([for n in local.nodes : contains(keys(local.cluster_host), n.host)])
      error_message = "A node of the cluster file names a host the file does not have."
    }
    precondition {
      condition     = alltrue([for n in local.nodes : n.zone == "" || n.zone == try(local.host_az[n.host], "")])
      error_message = "A node's zone must be the AZ its host's addresses place it in: ${jsonencode({ for n in local.nodes : n.host => { zone = n.zone, az = try(local.host_az[n.host], "") } if n.zone != "" && n.zone != try(local.host_az[n.host], "") })}"
    }
  }
}

resource "aws_vpc" "x2" {
  cidr_block           = local.vpc_cidr
  enable_dns_hostnames = true
  tags                 = merge(var.tags, { Name = local.name })
}

resource "aws_internet_gateway" "x2" {
  vpc_id = aws_vpc.x2.id
  tags   = merge(var.tags, { Name = local.name })
}

resource "aws_subnet" "x2" {
  for_each          = local.subnet
  vpc_id            = aws_vpc.x2.id
  cidr_block        = each.value.cidr
  availability_zone = each.value.az
  tags              = merge(var.tags, { Name = each.value.name })
  depends_on        = [terraform_data.check]
}

# Every subnet routes to the internet through the gateway, so every host reaches it.
resource "aws_route_table" "x2" {
  vpc_id = aws_vpc.x2.id
  route {
    cidr_block = "0.0.0.0/0"
    gateway_id = aws_internet_gateway.x2.id
  }
  tags = merge(var.tags, { Name = local.name })
}

resource "aws_route_table_association" "x2" {
  for_each       = aws_subnet.x2
  subnet_id      = each.value.id
  route_table_id = aws_route_table.x2.id
}

# The VPC and the admin ranges reach every port of every host's ctrl and ext addresses:
# ssh, the gateways and the console that x2ui serves.  Every host reaches the internet.
resource "aws_security_group" "x2" {
  name   = local.name
  vpc_id = aws_vpc.x2.id
  ingress {
    from_port   = 0
    to_port     = 0
    protocol    = "-1"
    cidr_blocks = concat([local.vpc_cidr], var.admin_cidrs)
  }
  egress {
    from_port   = 0
    to_port     = 0
    protocol    = "-1"
    cidr_blocks = ["0.0.0.0/0"]
  }
  tags = merge(var.tags, { Name = local.name })
}

# The int network carries replication and consensus, and x2 admits a peer there by its
# address and the cluster cookie, so only the int ENIs reach an int ENI: no other host or
# pod of the VPC does.
resource "aws_security_group" "int" {
  name   = "${local.name}-int"
  vpc_id = aws_vpc.x2.id
  ingress {
    from_port = 0
    to_port   = 0
    protocol  = "-1"
    self      = true
  }
  egress {
    from_port   = 0
    to_port     = 0
    protocol    = "-1"
    cidr_blocks = ["0.0.0.0/0"]
  }
  tags = merge(var.tags, { Name = "${local.name}.int" })
}

# The ENIs, at the file's addresses.
resource "aws_network_interface" "x2" {
  for_each        = local.eni
  subnet_id       = aws_subnet.x2[each.value.subnet].id
  private_ips     = [each.value.address]
  security_groups = [each.value.net == "int" ? aws_security_group.int.id : aws_security_group.x2.id]
  tags            = merge(var.tags, var.eni_tags, { Name = "${local.name}.${each.key}" })
}
