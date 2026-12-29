variable "github_repository" {
  type = string
  # the repository has immutable OIDC subjects: owner and name carry their ids
  description = "The only GitHub repository allowed to publish, as owner@id/name@id."
  default     = "MeshInspector@80910777/SI@1492986872"
}

variable "github_environment" {
  type        = string
  description = "The GitHub environment of github_repository whose jobs may publish to this account: dev, qa, production."
}

variable "expire_days" {
  type        = number
  description = "Days a published version is kept; null keeps it for good. S3 does not know which version is the active one."
  default     = null
}

variable "tags" {
  type    = map(string)
  default = {}
}
