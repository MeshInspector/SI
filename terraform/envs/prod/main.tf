module "ecr_images" {
  source = "../../modules/ecr_images"

  github_environment = "production"
  tags               = var.tags
}
