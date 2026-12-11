module "ecr_images" {
  source = "../../modules/ecr_images"

  github_environment = "dev"
  tags               = var.tags
}
