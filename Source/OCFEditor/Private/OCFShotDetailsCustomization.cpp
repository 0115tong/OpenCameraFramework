// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "OCFShotDetailsCustomization.h"
#include "OCFSolverPickerFilter.h"
#include "Validation/OCFShotValidation.h"

#include "Core/OCFShot.h"
#include "Core/OCFSolver.h"
#include "Core/OCFExtension.h"

#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "PropertyHandle.h"
#include "PropertyRestriction.h"

#include "Styling/AppStyle.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "OCFShotDetails"

TSharedRef<IDetailCustomization> FOCFShotDetailsCustomization::MakeInstance()
{
	return MakeShared<FOCFShotDetailsCustomization>();
}

void FOCFShotDetailsCustomization::CustomizeDetails(IDetailLayoutBuilder& B)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	B.GetObjectsBeingCustomized(Objects);

	// First phase: only customize on single selection. Multi-select strategy is deferred.
	if (Objects.Num() != 1) return;

	UOCFShot* Shot = Cast<UOCFShot>(Objects[0].Get());
	if (!Shot) return;

	UClass* ShotClass = Shot->GetClass();
	const TWeakObjectPtr<UClass> ShotClassWeak(ShotClass);

	// Shared warning-row builder.
	auto AddWarningRow = [&B](FName CategoryName, const FText& FilterText, const FText& Message, const TCHAR* IconBrush)
	{
		IDetailCategoryBuilder& Cat = B.EditCategory(CategoryName);
		Cat.AddCustomRow(FilterText)
		.WholeRowContent()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(2.f, 0.f)
			[
				SNew(SImage).Image(FAppStyle::Get().GetBrush(IconBrush))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.f, 0.f)
			[
				SNew(STextBlock)
				.Text(Message)
				.ToolTipText(Message)
				.AutoWrapText(true)
			]
		];
	};

	// ── L1: per-slot picker restrictions (Stage statically known per slot) ──
	auto ApplySolverFilter = [&B, &ShotClassWeak](FName PropName, EOCFStage Stage)
	{
		const TSharedRef<IPropertyHandle> H = B.GetProperty(PropName);
		if (!H->IsValidHandle()) return;

		const TSharedRef<FPropertyRestriction> R = MakeShared<FPropertyRestriction>(
			LOCTEXT("SolverSlotFilterReason", "Only Solvers whose declared Stage matches this slot and whose required Traits are all implemented by this Shot are selectable."));
		R->AddClassFilter(MakeShared<FOCFSolverPickerFilter>(Stage, ShotClassWeak));
		H->AddRestriction(R);
	};

	ApplySolverFilter(GET_MEMBER_NAME_CHECKED(UOCFShot, PoseSolver), EOCFStage::Pose);
	ApplySolverFilter(GET_MEMBER_NAME_CHECKED(UOCFShot, NoiseSolver), EOCFStage::Noise);
	ApplySolverFilter(GET_MEMBER_NAME_CHECKED(UOCFShot, FinalizeSolver), EOCFStage::Finalize);

	// Extensions array (best-effort): attach the trait filter to each existing element handle.
	// The array handle itself is best-effort only; do not rely on cascade to new elements.
	{
		const TSharedRef<IPropertyHandle> ArrH = B.GetProperty(GET_MEMBER_NAME_CHECKED(UOCFShot, Extensions));
		if (ArrH->IsValidHandle())
		{
			const TSharedRef<FPropertyRestriction> R = MakeShared<FPropertyRestriction>(
				LOCTEXT("ExtensionFilterReason", "Only Extensions whose required Traits are all implemented by this Shot are selectable."));
			R->AddClassFilter(MakeShared<FOCFExtensionPickerFilter>(ShotClassWeak));

			if (const TSharedPtr<IPropertyHandleArray> Arr = ArrH->AsArray())
			{
				uint32 NumElements = 0;
				Arr->GetNumElements(NumElements);
				for (uint32 i = 0; i < NumElements; ++i)
				{
					Arr->GetElement(static_cast<int32>(i))->AddRestriction(R);
				}
			}
		}
	}

	// ── L2: inline issues, rendered from the shared validation truth-source ──
	// Same issues L3 enforces at save time; here they are non-blocking hints.
	// Severity maps to icon only (L2 never blocks): Info → info, Warning/Error → warning.
	static const TCHAR* WarningIcon = TEXT("Icons.Warning");
	static const TCHAR* InfoIcon = TEXT("Icons.Info");

	TArray<FOCFValidationIssue> Issues;
	OCFShotValidation::GatherShotIssues(Shot, Issues);
	for (const FOCFValidationIssue& Issue : Issues)
	{
		const TCHAR* Icon = (Issue.Severity == EOCFValidationSeverity::Info) ? InfoIcon : WarningIcon;
		const FText FilterText = Issue.ObjectName.IsEmpty()
			? FText::FromName(Issue.Category)
			: FText::FromString(Issue.ObjectName);
		AddWarningRow(Issue.Category, FilterText, Issue.Message, Icon);
	}
}

#undef LOCTEXT_NAMESPACE
