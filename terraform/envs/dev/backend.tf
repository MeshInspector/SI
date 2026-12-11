terraform {
  backend "s3" {
    bucket       = "adalisk-terraform-state-dev"
    key          = "cloud-team/dev/smileinspector-images/terraform.tfstate"
    region       = "us-east-1"
    use_lockfile = true
    encrypt      = true
  }
}
