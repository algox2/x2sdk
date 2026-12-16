# network

The network of an X2 cluster on AWS, read from the cluster file
`x2sdk/conf/cluster/<cluster>.yaml`: the VPC (the /16 holding the ctrl cidr) with its
internet gateway and route table, one subnet per network and AZ, the security groups,
and one ENI per host and network at the file's address.  The VPC and `admin_cidrs` reach
every port of the ctrl and ext addresses; only the int ENIs reach an int ENI, since x2
admits a peer on int by its address and the cluster cookie.  The reference root
`x2sdk/conf/tofu` and the EKS root call it, and pass its outputs whole to the `hosts`
module.

## Inputs

| Input           | Meaning                                                              |
| --------------- | -------------------------------------------------------------------- |
| cluster_file    | path of the cluster file                                             |
| bench_file      | path of a bench file, whose workers and extra hosts join the hosts   |
| azs, az_newbits | the AZs, and the bits that split each network's cidr among them      |
| primary_network | network of each instance's primary interface, which gets no ENI      |
| admin_cidrs     | ranges that reach every port, beside the VPC                         |
| tags, eni_tags  | tags of every resource, and of the ENIs alone                        |

- azs: the AZs of a file whose nodes name no zone, empty for the region's first AZ; the
  zones the file's nodes name, in the order they first appear, win over azs.  Output `azs`
  gives the AZs taken.
- primary_network: ctrl in the reference root, where ssh reaches a host at its ctrl
  address; empty puts the primary on a subnet the root makes, such as an EKS node subnet,
  and gives every network an ENI.

## Outputs

`hosts` gives each host whether it comes from the bench file (`extra`), its AZ, hostsize, memgb (the RAM in GiB the cluster file states for it, or null), root_gb, drives, per network its address,
prefix, subnet, gateway and network cidr, and per ENI its id, MAC, address and device
index.  `name`, `primary_network`, `vpc_id`, `vpc_cidr`, `internet_gateway_id`,
`route_table_id`, `security_group_id`, `int_security_group_id` and `subnets` give the
rest.

## Placement and checks

With one AZ a network's subnet is its cidr.  With several, AZ number `i` (its place in
`azs`) gets `cidrsubnet(cidr, az_newbits, i)`, the subnet key is `<network>/<i>`, and a
host lies in the AZ whose subnets hold its addresses.  A host's ENIs take device indexes
1, 2, ... in the order ctrl, ext, int, skipping the primary network.  The plan stops when
a network lacks a cidr, a bench file's host takes a name of the file's, a host lacks an address
on the primary network, a host's addresses span AZs, an address is one of the five AWS
keeps in a subnet, or a node's `zone:` is not its host's AZ.

`tofu test` in this directory checks the placement on the fixtures in `tests/` with a
mock provider.
