variable "cluster_file" {
  description = "Path of the cluster file, x2sdk/conf/cluster/<cluster>.yaml: networks, hosts, nodes"
  type        = string
}

variable "bench_file" {
  description = "Path of a bench file, x2sdk/conf/bench/<bench>.yaml, whose workers and extra hosts join the file's hosts; empty: none"
  type        = string
  default     = ""
}

variable "azs" {
  description = "AZs of the hosts of a file whose nodes name no zone, in order (AZ i gets subnet i of each network's cidr); the zones the file's nodes name win; empty: the region's first AZ"
  type        = list(string)
  default     = []

  validation {
    condition     = length(distinct(var.azs)) == length(var.azs)
    error_message = "azs names each AZ once."
  }
}

variable "az_newbits" {
  description = "Bits added to each network's prefix for its per-AZ subnets; null takes ceil(log2(length(azs))), 0 for one AZ"
  type        = number
  default     = null
}

variable "primary_network" {
  description = "Network of each instance's primary interface, which gets no ENI here: ctrl, or empty for a primary on a subnet the root makes"
  type        = string
  default     = "ctrl"

  validation {
    condition     = contains(["", "ctrl", "ext", "int"], var.primary_network)
    error_message = "primary_network is ctrl, ext, int or empty."
  }
}

variable "admin_cidrs" {
  description = "Address ranges that reach every port of every host, beside the VPC"
  type        = list(string)
  default     = []
}

variable "tags" {
  description = "Tags of every resource, beside Name"
  type        = map(string)
  default     = {}
}

variable "eni_tags" {
  description = "Tags of every ENI, beside tags, such as the VPC CNI's node.k8s.amazonaws.com/no_manage"
  type        = map(string)
  default     = {}
}
