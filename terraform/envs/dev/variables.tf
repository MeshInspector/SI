variable "region" {
  type    = string
  default = "us-east-1"
}

variable "tags" {
  type = map(string)
  default = {
    Environment = "dev"
    Team        = "cloud-team"
    ManagedBy   = "Terraform"
    Service     = "smileinspector-images"
    Project     = "SmileInspector"
  }
}
