variable "network" {
  description = "The network module's outputs (pass the whole module): name, primary_network, security_group_id, and hosts with their extra flag, AZ, hostsize, drives, networks and ENIs"
  type = object({
    name              = string
    primary_network   = string
    security_group_id = string
    hosts             = any
  })
}

variable "ami_id" {
  description = "AMI of every host; a change replaces no host (ignore_changes)"
  type        = string
}

variable "key_name" {
  description = "EC2 key pair whose key ssh admits; null for none"
  type        = string
  default     = null
}

variable "iam_instance_profile" {
  description = "Instance profile of every host of the cluster file; an extra host gets none.  Null for none"
  type        = string
  default     = null
}

variable "user_data" {
  description = "Base64 user data per host name, run at its first boot; a host left out gets none"
  type        = map(string)
  default     = {}
}

variable "primary_subnet_ids" {
  description = "Subnet of the primary interface per AZ, when the network's primary_network is empty, such as the EKS node subnets"
  type        = map(string)
  default     = {}
}

variable "primary_security_group_ids" {
  description = "Security groups of the primary interface when the network's primary_network is empty, such as the EKS node security group"
  type        = list(string)
  default     = []
}

variable "drives" {
  description = "Make an EBS volume for each drive of the cluster file; false when something else makes them, such as kubex2's StorageClass"
  type        = bool
  default     = true
}

variable "root_gb" {
  description = "Root volume size in GB of a host whose file gives no root_gb"
  type        = number
  default     = 20
}

variable "root_encrypted" {
  description = "Encrypt the root volume; null leaves the account's default"
  type        = bool
  default     = null
}

variable "imds_hop_limit" {
  description = "IMDSv2 only, with this PUT response hop limit; 1 keeps the instance role's credentials from pods on a pod network.  Null leaves the AMI's metadata options"
  type        = number
  default     = null

  validation {
    condition     = var.imds_hop_limit == null || try(var.imds_hop_limit >= 1 && var.imds_hop_limit <= 64, false)
    error_message = "imds_hop_limit is null or 1 to 64."
  }
}

variable "placement_strategy" {
  description = "Placement group of the hosts: precision-time (the AWS PTP clock, with a cluster group inside it), cluster, spread, partition, or empty for none"
  type        = string
  default     = "precision-time"

  validation {
    condition     = contains(["", "precision-time", "cluster", "spread", "partition"], var.placement_strategy)
    error_message = "placement_strategy is empty, precision-time, cluster, spread or partition."
  }
}

variable "create_timeout" {
  description = "Create and update timeout of an instance; short, so a capacity shortage fails fast"
  type        = string
  default     = "5m"
}

variable "tags" {
  description = "Tags of every resource, beside Name"
  type        = map(string)
  default     = {}
}

variable "instance_tags" {
  description = "Tags of every instance of the cluster file, beside tags, such as kubernetes.io/cluster/<eks cluster>; an extra host gets tags alone"
  type        = map(string)
  default     = {}
}
