// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "Validation/OCFShotValidation.h"

#include "Shots/OCFVehicleChaseShot.h"
#include "Shots/OCFVehicleFreeLookShot.h"
#include "Shots/OCFCockpitShot.h"
#include "Solvers/OCFVehicleChasePoseSolver.h"
#include "Solvers/OCFVehicleOrbitPoseSolver.h"
#include "Solvers/OCFCockpitPoseSolver.h"

#if WITH_DEV_AUTOMATION_TESTS

// Intended default assemblies pass shared validation with no Error. Moved out of the runtime
// Vehicle/Cockpit suites: GatherShotIssues lives in OCFEditor, which OCFRuntimeTests must not link.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFVehicleShotAssemblyValidationTest,
	"OCF.Editor.VehicleShotAssemblyValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FOCFVehicleShotAssemblyValidationTest::RunTest(const FString& /*Parameters*/)
{
	// Chase = VehicleChasePose on a FollowTargetTrait carrier.
	UOCFVehicleChaseShot* Chase = NewObject<UOCFVehicleChaseShot>();
	Chase->PoseSolver = NewObject<UOCFVehicleChasePoseSolver>(Chase);

	// FreeLook = VehicleOrbitPose on a FollowTarget + AimInput carrier.
	UOCFVehicleFreeLookShot* FreeLook = NewObject<UOCFVehicleFreeLookShot>();
	FreeLook->PoseSolver = NewObject<UOCFVehicleOrbitPoseSolver>(FreeLook);

	for (const UOCFShot* Shot : { static_cast<const UOCFShot*>(Chase), static_cast<const UOCFShot*>(FreeLook) })
	{
		TArray<FOCFValidationIssue> Issues;
		OCFShotValidation::GatherShotIssues(Shot, Issues);
		for (const FOCFValidationIssue& Issue : Issues)
		{
			TestNotEqual(
				FString::Printf(TEXT("[%s] unexpected Error: %s"), *Shot->GetClass()->GetName(), *Issue.Message.ToString()),
				static_cast<int32>(Issue.Severity), static_cast<int32>(EOCFValidationSeverity::Error));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFCockpitAssemblyValidationTest,
	"OCF.Editor.CockpitAssemblyValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FOCFCockpitAssemblyValidationTest::RunTest(const FString& /*Parameters*/)
{
	UOCFCockpitShot* Shot = NewObject<UOCFCockpitShot>();
	Shot->PoseSolver = NewObject<UOCFCockpitPoseSolver>(Shot);

	TArray<FOCFValidationIssue> Issues;
	OCFShotValidation::GatherShotIssues(Shot, Issues);
	for (const FOCFValidationIssue& Issue : Issues)
	{
		TestNotEqual(
			FString::Printf(TEXT("[CockpitShot] unexpected Error: %s"), *Issue.Message.ToString()),
			static_cast<int32>(Issue.Severity), static_cast<int32>(EOCFValidationSeverity::Error));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
