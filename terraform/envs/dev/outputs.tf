output "repository_urls" {
  value = module.ecr_images.repository_urls
}

output "push_role_arn" {
  value = module.ecr_images.push_role_arn
}

output "installers_bucket" {
  value = module.installers.bucket
}

output "installers_publish_role_arn" {
  value = module.installers.publish_role_arn
}
