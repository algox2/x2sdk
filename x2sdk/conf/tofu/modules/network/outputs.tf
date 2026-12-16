output "name" {
  description = "Name of the cluster, the file's name"
  value       = local.name
}

output "primary_network" {
  description = "Network of each instance's primary interface, as given; the hosts module reads it"
  value       = var.primary_network
}

output "azs" {
  description = "The hosts' AZs, in order: AZ i holds subnet i of each network (var.azs, else the zones of the file's nodes, else the region's first)"
  value       = local.azs
}

output "vpc_id" {
  description = "The VPC"
  value       = aws_vpc.x2.id
}

output "vpc_cidr" {
  description = "The VPC's cidr, the /16 holding the ctrl network"
  value       = local.vpc_cidr
}

output "internet_gateway_id" {
  description = "The VPC's internet gateway"
  value       = aws_internet_gateway.x2.id
}

output "route_table_id" {
  description = "The route table of every subnet, whose default route is the internet gateway"
  value       = aws_route_table.x2.id
}

output "int_security_group_id" {
  description = "The security group of the int ENIs, which admits only its members"
  value       = aws_security_group.int.id
}

output "security_group_id" {
  description = "The security group of every interface of every host but the int ENIs, which the VPC and the admin ranges reach"
  value       = aws_security_group.x2.id
}

output "subnets" {
  description = "Each subnet, keyed <network>/<i>, i the AZ's place in azs: id, AZ, cidr, gateway and the network's cidr"
  value = { for k, s in local.subnet : k => {
    id      = aws_subnet.x2[k].id
    az      = s.az
    cidr    = s.cidr
    gateway = s.gateway
    network = s.network
  } }
}

# A host made from this output starts after the checks pass and its subnets route to the
# internet.
output "hosts" {
  description = "Each host: whether it is a host of the bench file (extra), AZ, hostsize, memgb (the RAM in GiB the file states, null when it states none), root_gb (null when the file gives none), drives, per network its address, prefix, subnet, gateway and network cidr, and per ENI its id, MAC, address and device index"
  value       = local.hosts
  depends_on  = [terraform_data.check, aws_route_table_association.x2]
}
