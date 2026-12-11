# terraform

Where the Linux images of SmileInspector are pushed: the ECR repositories `smileinspector` and
`smileinspector-console`, their lifecycle, and the role CI pushes with. One state file per environment in
`adalisk-terraform-state-<env>` under `cloud-team/<env>/smileinspector-images/`.

```
terraform/
  modules/ecr_images/   the whole stack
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
