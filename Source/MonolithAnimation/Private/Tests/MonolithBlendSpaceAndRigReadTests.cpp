// Copyright tumourlove. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "Animation/Skeleton.h"
#include "ControlRigBlueprintLegacy.h"
#include "Dom/JsonObject.h"
#include "MonolithAnimationActions.h"
#include "MonolithJsonUtils.h"
#include "MonolithToolRegistry.h"
#include "ReferenceSkeleton.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyController.h"

/**
 * Tests the blend space sample actions and the Control Rig read actions on assets that exist only in memory.
 * The engine API behind both differs between UE 5.8 and 5.9.
 */
BEGIN_DEFINE_SPEC(FMonolithBlendSpaceAndRigReadSpec, "Monolith.Animation.BlendSpaceAndRigRead",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	/** The assets of the running test. RF_Standalone keeps them until AfterEach. */
	TArray<UObject*> Assets;
	USkeleton* Skeleton = nullptr;
	UBlendSpace* BlendSpace = nullptr;
	UAnimSequence* FirstAnim = nullptr;
	UAnimSequence* SecondAnim = nullptr;

	template <typename T>
	T* MakeAsset(const TCHAR* Name)
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Game/Tests/Monolith/%s"), Name));
		T* Asset = NewObject<T>(Package, Name, RF_Public | RF_Standalone);
		Assets.Add(Asset);
		return Asset;
	}

	/** Returns the parameters of a sample action on BlendSpace. The index is left out when it is INDEX_NONE. */
	TSharedPtr<FJsonObject> MakeParams(int32 Index, double X, double Y, const UAnimSequence* Anim) const
	{
		TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
		Params->SetStringField(TEXT("asset_path"), BlendSpace->GetPathName());
		if (Index != INDEX_NONE)
		{
			Params->SetNumberField(TEXT("sample_index"), Index);
		}
		Params->SetNumberField(TEXT("x"), X);
		Params->SetNumberField(TEXT("y"), Y);
		if (Anim)
		{
			Params->SetStringField(TEXT("anim_path"), Anim->GetPathName());
		}
		return Params;
	}

	bool AddSample(double X, double Y)
	{
		const FMonolithActionResult Result =
			FMonolithAnimationActions::HandleAddBlendSpaceSample(MakeParams(INDEX_NONE, X, Y, FirstAnim));
		return TestTrue(FString::Printf(TEXT("add at (%g, %g): %s"), X, Y, *Result.ErrorMessage), Result.bSuccess);
	}

END_DEFINE_SPEC(FMonolithBlendSpaceAndRigReadSpec)

void FMonolithBlendSpaceAndRigReadSpec::Define()
{
	AfterEach([this]()
	{
		for (UObject* Asset : Assets)
		{
			UPackage* Package = Asset->GetPackage();
			Asset->ClearFlags(RF_Public | RF_Standalone);
			Asset->MarkAsGarbage();
			Package->SetDirtyFlag(false);
			Package->MarkAsGarbage();
		}
		Assets.Reset();
	});

	Describe("Blend space samples", [this]()
	{
		BeforeEach([this]()
		{
			Skeleton = MakeAsset<USkeleton>(TEXT("SK_SampleTest"));
			{
				FReferenceSkeletonModifier Modifier(Skeleton);
				Modifier.Add(FMeshBoneInfo(TEXT("root"), TEXT("root"), INDEX_NONE), FTransform::Identity);
			}
			FirstAnim = MakeAsset<UAnimSequence>(TEXT("A_SampleTestFirst"));
			FirstAnim->SetSkeleton(Skeleton);
			SecondAnim = MakeAsset<UAnimSequence>(TEXT("A_SampleTestSecond"));
			SecondAnim->SetSkeleton(Skeleton);
			BlendSpace = MakeAsset<UBlendSpace>(TEXT("BS_SampleTest"));
			BlendSpace->SetSkeleton(Skeleton);
		});

		It("should widen the axis range for a new sample outside it", [this]()
		{
			const float Outside = BlendSpace->GetBlendParameter(0).Max + 50.0f;
			if (AddSample(Outside, 0.0))
			{
				TestEqual("samples", BlendSpace->GetNumberOfBlendSamples(), 1);
				TestTrue("the range holds the sample", BlendSpace->GetBlendParameter(0).Max >= Outside);
			}
		});

		It("should move a sample, replace its animation and report its index", [this]()
		{
			if (!AddSample(0.0, 0.0) || !AddSample(50.0, 0.0) || !AddSample(0.0, 50.0))
			{
				return;
			}
			const FMonolithActionResult Result =
				FMonolithAnimationActions::HandleEditBlendSpaceSample(MakeParams(0, 25.0, 25.0, SecondAnim));
			if (!TestTrue(FString::Printf(TEXT("edit: %s"), *Result.ErrorMessage), Result.bSuccess))
			{
				return;
			}
			TestEqual("samples", BlendSpace->GetNumberOfBlendSamples(), 3);
			const int32 Index = static_cast<int32>(Result.Result->GetNumberField(TEXT("index")));
			if (TestTrue("the reported index exists", BlendSpace->IsValidBlendSampleIndex(Index)))
			{
				const FBlendSample& Sample = BlendSpace->GetBlendSample(Index);
				TestEqual("position", Sample.SampleValue, FVector(25.0, 25.0, 0.0));
				TestTrue("animation", Sample.Animation == SecondAnim);
			}
		});

		It("should report an error for a move onto another sample and leave the sample in place", [this]()
		{
			if (!AddSample(0.0, 0.0) || !AddSample(50.0, 0.0))
			{
				return;
			}
			AddExpectedMessagePlain(TEXT("coincides with an existing sample"), ELogVerbosity::Warning,
				EAutomationExpectedMessageFlags::Contains, -1);
			const FMonolithActionResult Result =
				FMonolithAnimationActions::HandleEditBlendSpaceSample(MakeParams(0, 50.0, 0.0, SecondAnim));
			TestFalse("success", Result.bSuccess);
			TestEqual("position", BlendSpace->GetBlendSample(0).SampleValue, FVector::ZeroVector);
			TestTrue("animation", BlendSpace->GetBlendSample(0).Animation == FirstAnim);
		});

		It("should refuse an animation of another additive type and leave the blend space unchanged", [this]()
		{
			if (!AddSample(0.0, 0.0) || !AddSample(50.0, 0.0))
			{
				return;
			}
			SecondAnim->AdditiveAnimType = AAT_LocalSpaceBase;
			const FMonolithActionResult Result =
				FMonolithAnimationActions::HandleEditBlendSpaceSample(MakeParams(0, 25.0, 25.0, SecondAnim));
			TestFalse("success", Result.bSuccess);
			TestEqual("samples", BlendSpace->GetNumberOfBlendSamples(), 2);
			TestEqual("position", BlendSpace->GetBlendSample(0).SampleValue, FVector::ZeroVector);
			TestTrue("animation", BlendSpace->GetBlendSample(0).Animation == FirstAnim);
		});

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 9
		// Before UE 5.9 the engine accepts a position off the grid.
		It("should not widen the axis range for a refused position", [this]()
		{
			if (!AddSample(0.0, 0.0))
			{
				return;
			}
			FBlendParameter& Axis = const_cast<FBlendParameter&>(BlendSpace->GetBlendParameter(0));
			Axis.bSnapToGrid = true;
			const FBlendParameter Before = Axis;
			const FMonolithActionResult Result = FMonolithAnimationActions::HandleAddBlendSpaceSample(
				MakeParams(INDEX_NONE, Before.Max + 0.5f * Before.GetGridSize(), 0.0, FirstAnim));
			TestFalse("success", Result.bSuccess);
			TestEqual("maximum", Axis.Max, Before.Max);
			TestEqual("divisions", Axis.GridNum, Before.GridNum);
			TestEqual("samples", BlendSpace->GetNumberOfBlendSamples(), 1);
		});
#endif

		It("should delete a sample", [this]()
		{
			if (!AddSample(0.0, 0.0) || !AddSample(50.0, 0.0))
			{
				return;
			}
			TestTrue("success", FMonolithAnimationActions::HandleDeleteBlendSpaceSample(MakeParams(0, 0.0, 0.0, nullptr)).bSuccess);
			TestEqual("samples", BlendSpace->GetNumberOfBlendSamples(), 1);
			TestEqual("the remaining sample", BlendSpace->GetBlendSample(0).SampleValue, FVector(50.0, 0.0, 0.0));
		});
	});

	Describe("Control Rig reads", [this]()
	{
		It("should report a control's type, animation type and display name", [this]()
		{
			UControlRigBlueprint* Rig = MakeAsset<UControlRigBlueprint>(TEXT("CR_ReadTest"));
			URigHierarchyController* Controller = Rig->Hierarchy ? Rig->Hierarchy->GetController(true) : nullptr;
			if (!TestNotNull("hierarchy controller", Controller))
			{
				return;
			}
			FRigControlSettings Settings;
			Settings.ControlType = ERigControlType::Position;
			Settings.AnimationType = ERigControlAnimationType::AnimationControl;
			Settings.DisplayName = TEXT("Shown");
			Controller->AddControl(TEXT("Ctrl"), FRigElementKey(), Settings, FRigControlValue::Make<FVector3f>(FVector3f::ZeroVector),
				FTransform::Identity, FTransform::Identity, false);

			TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
			Params->SetStringField(TEXT("asset_path"), Rig->GetPathName());

			const FMonolithActionResult Info = FMonolithAnimationActions::HandleGetControlRigInfo(Params);
			if (TestTrue("info", Info.bSuccess) && TestEqual("elements", Info.Result->GetArrayField(TEXT("elements")).Num(), 1))
			{
				const TSharedPtr<FJsonObject> Element = Info.Result->GetArrayField(TEXT("elements"))[0]->AsObject();
				TestEqual("control type", Element->GetStringField(TEXT("control_type")), FString(TEXT("Position")));
				TestEqual("display name", Element->GetStringField(TEXT("display_name")), FString(TEXT("Shown")));
				TestTrue("animatable", Element->GetBoolField(TEXT("animatable")));
			}

			const FMonolithActionResult Variables = FMonolithAnimationActions::HandleGetControlRigVariables(Params);
			TestTrue("variables", Variables.bSuccess);
			TestTrue("the animatable control is listed", Variables.Result.IsValid()
				&& FMonolithJsonUtils::Serialize(Variables.Result).Contains(TEXT("AnimationControl")));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
