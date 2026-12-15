// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "UObject/PropertyPortFlags.h"

namespace OCFTestUtils
{
	// Synthetic (non-dictionary) gameplay tag: FromExportString with PPF_SerializedAsImportText
	// preserves the TagName on an UNREGISTERED tag without registering a global tag or going through
	// the native-tag manager — so no late-add "added too late" ensure, no Config/Tags entry, no
	// shipping tag-table pollution. Verified vs UE5.5 UGameplayTagsManager::ImportSingleGameplayTag
	// (bImportFromSerialize path: sets Tag.TagName, returns true; the invalid-tag warning is editor +
	// serialize-context only, which a direct FromExportString in a test does not have).
	// BOUNDARY: valid ONLY for == / IsValid() / wildcard-equality matching (what FindMatchingRule
	// uses). Do NOT use these for MatchesTag (hierarchy), container ops, dictionary lookup, or net
	// serialization.
	inline FGameplayTag MakeSyntheticTag(const TCHAR* Name)
	{
		FGameplayTag Tag;
		Tag.FromExportString(Name, PPF_SerializedAsImportText);
		check(Tag.IsValid());
		return Tag;
	}
}
