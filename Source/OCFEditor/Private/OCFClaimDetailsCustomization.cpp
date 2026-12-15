// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "OCFClaimDetailsCustomization.h"
#include "Validation/OCFClaimValidation.h"
#include "Core/OCFCameraClaim.h"

#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"

#include "Styling/AppStyle.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<IDetailCustomization> FOCFClaimDetailsCustomization::MakeInstance()
{
	return MakeShared<FOCFClaimDetailsCustomization>();
}

void FOCFClaimDetailsCustomization::CustomizeDetails(IDetailLayoutBuilder& B)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	B.GetObjectsBeingCustomized(Objects);

	if (Objects.Num() != 1)
	{
		return;
	}

	const UOCFCameraClaim* Claim = Cast<UOCFCameraClaim>(Objects[0].Get());
	if (!Claim)
	{
		return;
	}

	static const TCHAR* WarningIcon = TEXT("Icons.Warning");
	static const TCHAR* InfoIcon = TEXT("Icons.Info");

	TArray<FOCFValidationIssue> Issues;
	OCFClaimValidation::GatherClaimIssues(Claim, Issues);
	for (const FOCFValidationIssue& Issue : Issues)
	{
		const TCHAR* Icon = (Issue.Severity == EOCFValidationSeverity::Info) ? InfoIcon : WarningIcon;
		const FText FilterText = Issue.ObjectName.IsEmpty()
			? FText::FromName(Issue.Category)
			: FText::FromString(Issue.ObjectName);

		IDetailCategoryBuilder& Cat = B.EditCategory(Issue.Category);
		Cat.AddCustomRow(FilterText)
		.WholeRowContent()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(2.f, 0.f)
			[
				SNew(SImage).Image(FAppStyle::Get().GetBrush(Icon))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.f, 0.f)
			[
				SNew(STextBlock)
				.Text(Issue.Message)
				.ToolTipText(Issue.Message)
				.AutoWrapText(true)
			]
		];
	}
}
