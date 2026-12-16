output "hosts" {
  description = "Each host: instance id, AZ, primary private address, the public address of its ctrl address, the MAC of each interface by network (primary for the primary of an empty primary_network), the EBS volume of each drive by device"
  value = { for name, h in local.hosts : name => {
    instance_id = aws_instance.x2[name].id
    az          = h.az
    private_ip  = aws_instance.x2[name].private_ip
    public_ip   = contains(keys(aws_eip.ctrl), "${name}/ctrl") ? aws_eip.ctrl["${name}/ctrl"].public_ip : aws_instance.x2[name].public_ip
    mac = merge(
      { (local.primary != "" ? local.primary : "primary") = data.aws_network_interface.primary[name].mac_address },
      { for net, e in h.enis : net => e.mac },
    )
    volume_id = { for k, d in local.drive : d.device => aws_ebs_volume.x2[k].id if d.host == name }
  } }
}
