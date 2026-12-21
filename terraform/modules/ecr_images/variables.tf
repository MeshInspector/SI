variable "repositories" {
  type        = list(string)
  description = "One ECR repository per image linux/docker/Dockerfile makes."
  default     = ["smileinspector", "smileinspector-console"]
}

variable "github_repository" {
  type        = string
  # the repository has immutable OIDC subjects: owner and name carry their ids
  description = "The only GitHub repository allowed to push, as owner@id/name@id."
  default     = "MeshInspector@80910777/SI@1492986872"
}

variable "github_environment" {
  type        = string
  description = "The GitHub environment of github_repository whose jobs may push to this account: dev, qa, production."
}

variable "keep_images" {
  type        = number
  description = "Images kept per repository, several GB each."
  default     = 10
}

variable "keep_service_bases" {
  type        = number
  description = "Images tagged cloud-si-* kept apart from keep_images: the bases cloud-smileinspector built on."
  default     = 20
}

variable "tags" {
  type    = map(string)
  default = {}
}
