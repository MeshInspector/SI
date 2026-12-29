module "ecr_images" {
  source = "../../modules/ecr_images"

  github_environment = "dev"
  tags               = var.tags
}

module "installers" {
  source = "../../modules/installers"

  github_environment = "dev"
  # every build of main is published here
  expire_days = 90
  tags        = merge(var.tags, { Service = "smileinspector-installers" })
}
