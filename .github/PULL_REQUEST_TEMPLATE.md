## Summary

<!-- Briefly describe what this PR changes and why. 支持中文或英文。 -->

## Motivation & Context

<!-- Link related issue(s) if applicable: Closes #... -->

## Checklist

- [ ] Target branch is `main`
- [ ] All new/modified plugin source files include `// Copyright OpenCameraFramework Contributors. All Rights Reserved.`
- [ ] Built host UE 5.5 Editor target with zero warnings/errors
- [ ] Ran `Automation RunTests OCF` and verified all 144+ tests pass
- [ ] If adding a native C++ `UOCFSolver` or `UOCFExtension`, implemented `SerializeState(FArchive& Ar)` (or explicit empty override)
- [ ] Updated relevant bilingual documentation (`Docs/` & `Docs/zh-CN/`) and `CHANGELOG.md` if public API or behavior changed
