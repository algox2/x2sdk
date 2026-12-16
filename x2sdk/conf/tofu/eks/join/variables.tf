variable "cluster" {
  description = "Name of the x2 cluster, the cluster file's name: the x2.algox2.com/cluster label and the taint"
  type        = string
}

variable "nodes" {
  description = "The nodes to join, by name: host (the cluster file's host), max_pods, x2nodes (the x2 nodes it may run, x2topo's names), x2_macs (the MACs of the ENIs its x2 pod takes, in device-index order), own_enis (the ENIs the host's OS manages, each MAC and address: those of a host that runs no x2 node)"
  type = map(object({
    host     = string
    max_pods = number
    x2nodes  = list(string)
    x2_macs  = list(string)
    own_enis = optional(list(object({ mac = string, address = string })), [])
  }))

  validation {
    condition     = alltrue([for n in var.nodes : alltrue([for x in n.x2nodes : can(regex("^[-.a-z0-9]+$", x))])])
    error_message = "An x2 node's name holds letters, digits, '-' and '.'."
  }
}

variable "plain" {
  description = "The hosts that join nothing (a bench file's workers and extra hosts), by name: own_enis, each MAC and address of the ENIs the host's OS manages"
  type = map(object({
    own_enis = list(object({ mac = string, address = string }))
  }))
  default = {}
}

variable "x2tune_ssim" {
  description = "The rows x2tune reads, as deploy.yml writes the instance's x2tune.ssim from x2topo; each node gets the rows of its x2 nodes"
  type        = string
}

variable "image" {
  description = "The x2-server image, as kubex2's spec.image.server names it, whose x2tune the per-boot script runs"
  type        = string

  validation {
    condition     = can(regex("^[-.a-zA-Z0-9_:/@]+$", var.image))
    error_message = "image is a registry/repository:tag or @digest reference."
  }
}

variable "os" {
  description = "Node OS: ubuntu (Canonical's Ubuntu 24.04 EKS AMI, joined by its /etc/eks/bootstrap.sh) or al2023 (the EKS-optimized AL2023 AMI, joined by nodeadm)"
  type        = string
  default     = "ubuntu"

  validation {
    condition     = contains(["ubuntu", "al2023"], var.os)
    error_message = "os is ubuntu or al2023."
  }
}

variable "eks_cluster_name" {
  description = "Name of the EKS cluster the nodes join"
  type        = string
}

variable "eks_cluster_endpoint" {
  description = "API server endpoint of the EKS cluster"
  type        = string
}

variable "eks_cluster_certificate_authority_data" {
  description = "Base64 CA certificate of the EKS cluster"
  type        = string
}

variable "eks_service_cidr" {
  description = "Service cidr of the EKS cluster, for the kubelet's cluster DNS address"
  type        = string
}

variable "node_labels" {
  description = "Extra kubelet labels of every node, beside the x2.algox2.com/ ones"
  type        = map(string)
  default     = {}
}
