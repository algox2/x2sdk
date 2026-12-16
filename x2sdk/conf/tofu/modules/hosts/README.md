# hosts

The hosts of an X2 cluster on AWS: one EC2 instance per host of the `network` module's
`hosts` output, its ENIs attached at their device indexes, one gp3 EBS volume per drive
at 1000 MB/s and 16000 IOPS, and a placement group.  Pass the network module whole as
`network`.

## Primary interface

With the network's `primary_network` set (ctrl in the reference root), each instance's
primary interface sits on that network at the host's address.  With it empty, the primary
sits on `primary_subnet_ids[<az>]` with `primary_security_group_ids` and no public
address, as an EKS node's does, and the host's ctrl address is on an ENI.

## Public address

Every host's ctrl address has a public address, which ssh, Ansible, x2cli and a browser
reach the host at from the admin ranges that the network module's security group admits:

- ctrl on the primary interface (the reference root): the instance's public IP
  (`associate_public_ip_address`);
- ctrl on an ENI (the EKS root): an EIP on that ENI (`aws_eip.ctrl`).  The EIP and the ENI
  outlive the instance, so a replaced host keeps its public address.

## Checks

The plan stops when a host's hostsize takes fewer network interfaces than the primary and
its ENIs, or when a host's memgb (the RAM in GiB the cluster file states, which x2topo
sizes its nodes to) exceeds its hostsize's RAM in AWS's instance-type spec.

## Inputs

| Input                | Meaning                                                          |
| -------------------- | ---------------------------------------------------------------- |
| network              | the network module's outputs                                     |
| ami_id               | AMI of every host; a new one replaces no host                    |
| key_name             | EC2 key pair, or null                                            |
| iam_instance_profile | instance profile of the file's hosts, or null                    |
| user_data            | base64 user data per host, run at its first boot                 |
| primary_subnet_ids   | primary subnet per AZ, when primary_network is empty             |
| drives               | make a volume per drive; false when something else makes them    |
| root_gb              | root size of a host whose file gives no root_gb, 20 GB           |
| imds_hop_limit       | IMDSv2 only with this hop limit; null leaves the AMI's options   |
| placement_strategy   | precision-time (default), cluster, spread, partition or empty    |
| create_timeout       | instance create and update timeout, 5m                           |

- iam_instance_profile, instance_tags: an extra host (a bench file's worker, `extra` in
  the network module's output) gets neither, since it joins nothing the root joins.
- placement_strategy: precision-time puts every host on hardware with the AWS PTP clock,
  in a cluster group inside the precision-time group, which the aws cli makes and
  deletes, since the provider cannot give a group a parent.  cluster and precision-time
  need the hosts in one AZ.

## Outputs

`hosts` gives each host its instance id, AZ, private address, the public address of its
ctrl address, the MAC of each interface by network (`primary` for a primary on no network
of the file) and the EBS volume of each drive by device.

`tofu test` in this directory checks both kinds of primary interface and their public
addresses with a mock provider.
