#!/usr/bin/env bash
# 发布只读 tag。单独的手动任务仅可创建新 ref，禁止覆盖或通过重跑恢复。
set -euo pipefail
die() { echo "Release tag: $*" >&2; exit 1; }

[[ $RELEASE_TAG =~ ^v[0-9]+\.[0-9]+\.[0-9]+([+-][A-Za-z0-9.+-]+)?$ ]] || die "invalid version"
ref="refs/tags/$RELEASE_TAG"
git check-ref-format "$ref" || die "invalid ref"
[[ $GITHUB_SHA =~ ^[0-9a-f]{40}$ && $(git rev-parse HEAD) == "$GITHUB_SHA" ]] ||
  die "checkout differs from workflow SHA"

case ${1:-} in
  create)
    [[ $GITHUB_EVENT_NAME == workflow_dispatch && $GITHUB_REF == refs/heads/sheng &&
       $GITHUB_RUN_ATTEMPT == 1 && $CREATE_TAG_ONLY == true ]] || die "creation not authorized"
    gh api --method POST "repos/$GITHUB_REPOSITORY/git/refs" -f ref="$ref" -f sha="$GITHUB_SHA" --silent
    ;;
  verify) ;;
  *) die "usage: $0 verify|create" ;;
esac

# 附注 tag 第一行是 tag 对象。必须检查剥离后的提交，禁止缺失时回退到 --target。
refs=$(git ls-remote --exit-code origin "$ref" "$ref^{}") || die "remote tag missing or unreachable"
target=$(awk -v ref="$ref" '
  $2 == ref { tag = $1; tags++; next }
  $2 == ref "^{}" { commit = $1; peeled++; next }
  { exit 1 }
  END { if (tags != 1 || peeled > 1) exit 1; print (peeled ? commit : tag) }
' <<< "$refs") || die "unexpected remote refs"
[[ $target == "$GITHUB_SHA" ]] || die "remote tag no longer points at the approved commit"
