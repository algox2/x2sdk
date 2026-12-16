# The parameters of a deploy on Amazon EKS.  The cluster itself is its file,
# x2sdk/conf/cluster/<cluster>.yaml, as in the reference root x2sdk/conf/tofu, whose
# variables cluster, bench, region, public_key and admin_cidr mean the same here.

variable "cluster" {
  description = "Name of the cluster; its file is x2sdk/conf/cluster/<cluster>.yaml.  The EKS cluster takes the file's name"
  type        = string
}

variable "bench" {
  description = "Name of the benchmark whose workers and extra hosts to make, x2sdk/conf/bench/<bench>.yaml; empty makes none.  A bench needs os ubuntu and public_key"
  type        = string
  default     = ""
}

variable "region" {
  description = "AWS region of the cluster"
  type        = string
  default     = "us-east-1"
}

variable "azs" {
  description = "AZs of the hosts of a file whose nodes name no zone, in the order the file's per-AZ subnets assume; the zones the file's nodes name win; empty: the region's first AZ"
  type        = list(string)
  default     = []
}

variable "admin_cidr" {
  description = "Address ranges that may reach the hosts on every port and the EKS API, comma-separated, such as 203.0.113.7/32"
  type        = string
}

variable "public_key" {
  description = "Public half of the ssh key the hosts and the bench workers admit as ubuntu; empty for none (SSM's shell reaches a node)"
  type        = string
  default     = ""
}

variable "kubernetes_version" {
  description = "Kubernetes version of the EKS cluster"
  type        = string
  default     = "1.35"
}

variable "os" {
  description = "OS of the x2 nodes: ubuntu (Canonical's Ubuntu 24.04 EKS AMI, the reference deploy's OS and kernel) or al2023 (the EKS-optimized AL2023 AMI)"
  type        = string
  default     = "ubuntu"

  validation {
    condition     = contains(["ubuntu", "al2023"], var.os)
    error_message = "os is ubuntu or al2023."
  }
}

variable "ami_id" {
  description = "AMI of every x2 node in place of the os's EKS AMI from SSM; it must be an image of the os"
  type        = string
  default     = ""
}

variable "root_gb" {
  description = "Root volume size in GB of an x2 node; it holds the container images"
  type        = number
  default     = 50
}

variable "x2tune_ssim" {
  description = "The rows x2tune reads, as x2sdk/conf/deploy/deploy.yml writes them to the instance's x2tune.ssim from x2topo: x2db.x2node, then x2db.nodeintf and x2db.core; each host's per-boot script sizes its huge-page pool from its node's rows"
  type        = string
}

variable "image" {
  description = "The x2-server image of the X2Cluster (kubex2's spec.image.server), whose x2tune each x2 node runs at every boot"
  type        = string
}

variable "max_pods" {
  description = "kubelet maxPods of an x2 node; null computes it from the primary ENI's addresses (the x2 ENIs carry no pods)"
  type        = number
  default     = null
}

variable "placement_strategy" {
  description = "Placement group of the hosts: empty, precision-time (the AWS PTP clock, as the reference root) or cluster for one AZ, spread or partition for any"
  type        = string
  default     = ""
}

variable "system_instance_type" {
  description = "Instance type of the system node group"
  type        = string
  default     = "t3.medium"
}

variable "system_nodes" {
  description = "Nodes of the system node group"
  type        = number
  default     = 2
}

variable "mtu" {
  description = "MTU of the x2 interfaces, which kubex2 sets (x2cluster_network)"
  type        = number
  default     = 9001
}

variable "tags" {
  description = "Default tags of every resource"
  type        = map(string)
  default     = {}
}
