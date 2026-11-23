# What the playbook needs beyond the files: for each machine, its public
# address, which Ansible reaches it at; the MAC address of each interface,
# which names the interface on the host; and the EBS volume behind each drive.  The private addresses are the files',
# so they are not repeated here.  Write it for the playbook with:
#   terraform output -json > <instdir>.tf.json
#
# A drive's volume_id lets the playbook find the drive on the host: a Nitro
# instance shows an EBS volume as an NVMe device whose serial is the volume id
# without its dash, whatever EC2 device name it was attached under.

output "machines" {
  description = "Each host and worker: its public address, the MAC of each interface, the EBS volume of each drive"
  value = {
    for name, m in local.machines : name => {
      public_ip = aws_instance.machine[name].public_ip
      mac = merge(
        { ctrl = data.aws_network_interface.ctrl[name].mac_address },
        { for key, i in local.machine_intf : i.net => aws_network_interface.data[key].mac_address if i.machine == name },
      )
      volume_id = { for key, d in local.host_drive : d.device => aws_ebs_volume.data[key].id if d.host == name }
    }
  }
}

output "console" {
  description = "The address of the x2ui console on each host under ui, for a browser"
  value       = [for h in lookup(local.cfg, "ui", []) : "http://${aws_instance.machine[h].public_ip}:${var.ui_port}"]
}
