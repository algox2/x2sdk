# The IAM of the EKS root: the x2 nodes' role, which their instance profile carries and the
# cluster admits with an EC2_LINUX access entry; and, by EKS Pod Identity, the EBS CSI
# driver's role.

data "aws_partition" "current" {}

data "aws_iam_policy_document" "ec2_assume" {
  statement {
    actions = ["sts:AssumeRole"]
    principals {
      type        = "Service"
      identifiers = ["ec2.amazonaws.com"]
    }
  }
}

data "aws_iam_policy_document" "pod_identity" {
  statement {
    actions = ["sts:AssumeRole", "sts:TagSession"]
    principals {
      type        = "Service"
      identifiers = ["pods.eks.amazonaws.com"]
    }
  }
}

# The x2 hosts' role: join, pull images, the VPC CNI on the primary
# ENI, and SSM's shell, which reaches a node with no key pair.
resource "aws_iam_role" "node" {
  name               = "${local.name}-x2-node"
  assume_role_policy = data.aws_iam_policy_document.ec2_assume.json
}

resource "aws_iam_role_policy_attachment" "node" {
  for_each = {
    worker = "AmazonEKSWorkerNodePolicy"
    ecr    = "AmazonEC2ContainerRegistryPullOnly"
    cni    = "AmazonEKS_CNI_Policy"
    ssm    = "AmazonSSMManagedInstanceCore"
  }
  role       = aws_iam_role.node.name
  policy_arn = "arn:${data.aws_partition.current.partition}:iam::aws:policy/${each.value}"
}

resource "aws_iam_instance_profile" "node" {
  name = "${local.name}-x2-node"
  role = aws_iam_role.node.name
}

# The EBS CSI driver's controller, which makes the volumes of kubex2's StorageClass.
resource "aws_iam_role" "ebs_csi" {
  name               = "${local.name}-ebs-csi"
  assume_role_policy = data.aws_iam_policy_document.pod_identity.json
}

resource "aws_iam_role_policy_attachment" "ebs_csi" {
  role       = aws_iam_role.ebs_csi.name
  policy_arn = "arn:${data.aws_partition.current.partition}:iam::aws:policy/service-role/AmazonEBSCSIDriverPolicy"
}
