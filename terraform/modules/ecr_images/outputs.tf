output "repository_urls" {
  value = { for name, repository in aws_ecr_repository.this : name => repository.repository_url }
}

output "push_role_arn" {
  description = "AWS_ECR_PUSH_ARN of the GitHub environment."
  value       = aws_iam_role.push.arn
}
