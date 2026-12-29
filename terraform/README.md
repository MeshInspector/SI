# terraform

Where the Linux images of SmileInspector are pushed: the ECR repositories `smileinspector` and
`smileinspector-console`, their lifecycle, and the role CI pushes with. One state file per environment in
`adalisk-terraform-state-<env>` under `cloud-team/<env>/smileinspector-images/`.

```
terraform/
  modules/ecr_images/   the images: repositories, lifecycle, push role
  modules/installers/   the installers: bucket and publish role, dev only so far
  envs/{dev,qa,prod}/   backend + tags of one account
```

## Applying

By hand, once per account and after a change here, from `envs/<env>/` with credentials that may create ECR
repositories and IAM roles:

```bash
terraform init
terraform apply
```

Then set the output `push_role_arn` as the variable `AWS_ECR_PUSH_ARN` of the GitHub environment of this
repository (`dev`, `qa`, `production`). CI (*Build Ubuntu x64 and Docker image* with `PUSH_TO_ECR`) only pushes:
it neither makes repositories nor changes their lifecycle.

## What is set the way it is on purpose

- **The lifecycle keeps two sets.** SmileInspector is pushed several times a day, and ECR keeps the last
  `keep_images` (10) of each repository. A service that builds its own image on one of them - cloud-smileinspector -
  tags that base `cloud-si-<tag>` when it builds; the first rule claims those (the last `keep_service_bases`, 20),
  so the second never expires them and a service build can be made again.
- **The push role is narrow.** `GitHubAction-SmileInspectorEcrPush` is trusted by GitHub OIDC only for the jobs of
  this repository that run in the GitHub environment of the account (`dev`, `qa`, `production`; the push job does),
  and may push to these two repositories only. The services deploy with `GitHubAction-AssumeRoleWithAction`,
  which may do anything in ECR; a build of the application does not need that.
- **Tags are mutable**: a rerun of a build pushes its tag again.

## The installers

`modules/installers` is the bucket *Publish installers to S3* (`publish-installers.yml`) copies the signed Windows and
macOS installers to, and the role it does that with. Every build of `main` is published to dev; the layout of the bucket
is described in `scripts/devops/publish_installers.py`. It is in the same state as the images.

After `terraform apply` in `envs/dev`, set two variables of the GitHub environment `dev`: `INSTALLERS_BUCKET` from the
output `installers_bucket` and `AWS_INSTALLERS_PUBLISH_ARN` from `installers_publish_role_arn`. Until both are set the
workflow publishes nothing and says so in a warning.

- **The publish role only adds.** It may put an object under `releases/` and only with `If-None-Match`, so a published
  file is never overwritten; it can neither read nor delete.
- **dev keeps a version for 90 days.** The rule does not know which version is the active one: with no build of `main`
  for that long, the active one goes too.
