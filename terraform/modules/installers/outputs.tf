output "bucket" {
  description = "INSTALLERS_BUCKET of the GitHub environment."
  value       = aws_s3_bucket.this.bucket
}

output "publish_role_arn" {
  description = "AWS_INSTALLERS_PUBLISH_ARN of the GitHub environment."
  value       = aws_iam_role.publish.arn
}
