# The addresses of a state made before the split into modules, mapped onto the modules',
# so such a state plans no change.  A subnet's key adds the place of its AZ in azs, 0
# for the one AZ of this root.

moved {
  from = terraform_data.names
  to   = module.network.terraform_data.check
}

moved {
  from = aws_vpc.x2
  to   = module.network.aws_vpc.x2
}

moved {
  from = aws_internet_gateway.x2
  to   = module.network.aws_internet_gateway.x2
}

moved {
  from = aws_subnet.x2["ctrl"]
  to   = module.network.aws_subnet.x2["ctrl/0"]
}

moved {
  from = aws_subnet.x2["int"]
  to   = module.network.aws_subnet.x2["int/0"]
}

moved {
  from = aws_subnet.x2["ext"]
  to   = module.network.aws_subnet.x2["ext/0"]
}

moved {
  from = aws_route_table.x2
  to   = module.network.aws_route_table.x2
}

moved {
  from = aws_route_table_association.x2["ctrl"]
  to   = module.network.aws_route_table_association.x2["ctrl/0"]
}

moved {
  from = aws_route_table_association.x2["int"]
  to   = module.network.aws_route_table_association.x2["int/0"]
}

moved {
  from = aws_route_table_association.x2["ext"]
  to   = module.network.aws_route_table_association.x2["ext/0"]
}

moved {
  from = aws_security_group.x2
  to   = module.network.aws_security_group.x2
}

moved {
  from = aws_network_interface.data
  to   = module.network.aws_network_interface.x2
}

moved {
  from = aws_placement_group.x2
  to   = module.hosts.aws_placement_group.x2[0]
}

moved {
  from = terraform_data.cluster_pg
  to   = module.hosts.terraform_data.cluster_pg[0]
}

moved {
  from = aws_instance.machine
  to   = module.hosts.aws_instance.x2
}

moved {
  from = aws_network_interface_attachment.data
  to   = module.hosts.aws_network_interface_attachment.x2
}

moved {
  from = aws_ebs_volume.data
  to   = module.hosts.aws_ebs_volume.x2
}

moved {
  from = aws_volume_attachment.data
  to   = module.hosts.aws_volume_attachment.x2
}
