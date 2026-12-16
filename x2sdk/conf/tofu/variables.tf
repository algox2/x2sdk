# The parameters of a deploy on AWS.  The cluster itself is its file,
# x2sdk/conf/cluster/<cluster>.yaml: the hosts, their addresses, their drives and the
# host size.  The workers and the extra hosts are the bench file's.  These variables say only what
# the files leave to the deploy.

variable "cluster" {
  description = "Name of the cluster; its file is x2sdk/conf/cluster/<cluster>.yaml"
  type        = string
}

variable "bench" {
  description = "Name of the benchmark whose workers and extra hosts to make, x2sdk/conf/bench/<bench>.yaml; empty makes none"
  type        = string
  default     = ""
}

variable "region" {
  description = "AWS region of the cluster"
  type        = string
  default     = "us-east-1"
}

variable "az" {
  description = "Availability zone of every machine of a file whose nodes name no zone, such as us-east-1b; the zone the file's nodes name wins; empty: the region's first"
  type        = string
  default     = ""
}

variable "public_key" {
  description = "Public half of the ssh key that Ansible logs in with as ubuntu"
  type        = string
  default     = "~/.ssh/id_ed25519.pub"
}

variable "ui_port" {
  description = "Port of the x2ui console, the deploy's x2ui_port, which admin_cidr reaches like every port"
  type        = number
  default     = 3000
}

variable "admin_cidr" {
  description = "Address ranges that may reach the machines on every port, comma-separated, such as 203.0.113.7/32"
  type        = string
}
