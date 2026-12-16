output "user_data" {
  description = "Each node's and each plain host's base64 cloud-init user data"
  value       = merge({ for name, d in data.cloudinit_config.x2 : name => d.rendered }, { for name, d in data.cloudinit_config.plain : name => d.rendered })
}

output "labels" {
  description = "The kubelet labels of each node"
  value       = local.labels
}

output "taint" {
  description = "The taint every node registers with, key=value:effect"
  value       = local.taint
}
