module "ecr_images" {
  source = "../../modules/ecr_images"

  github_environment = "qa"
  tags               = var.tags
}
