#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimInstanceProxy.h"
#include "AnimNodes/AnimNode_CopyPoseFromMesh.h"
#include "MetaHumanFaceFollowAnimInstance.generated.h"

struct FMetaHumanFaceFollowProxy : public FAnimInstanceProxy
{
    FMetaHumanFaceFollowProxy() = default;
    explicit FMetaHumanFaceFollowProxy(UAnimInstance* Instance) : FAnimInstanceProxy(Instance) {}

    FAnimNode_CopyPoseFromMesh CopyPoseNode;

    void Initialize(UAnimInstance* InAnimInstance) override
    {
        FAnimInstanceProxy::Initialize(InAnimInstance);
        CopyPoseNode.bUseAttachedParent = true;
        CopyPoseNode.bCopyCurves = false;
        FAnimationInitializeContext InitCtx(this);
        CopyPoseNode.Initialize_AnyThread(InitCtx);
    }

    void PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds) override
    {
        FAnimInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);
        CopyPoseNode.PreUpdate(InAnimInstance);
    }

    void Update(float DeltaSeconds) override
    {
        FAnimationUpdateContext UpdateCtx(this, DeltaSeconds);
        CopyPoseNode.Update_AnyThread(UpdateCtx);
    }

    bool Evaluate(FPoseContext& Output) override
    {
        CopyPoseNode.Evaluate_AnyThread(Output);
        return true;
    }
};

/**
 * Lightweight AnimInstance that copies skeletal pose from the attached parent body mesh
 * while preserving all 800+ facial bones on Face_Archetype_Skeleton for GPUSkinCache & Groom bindings.
 */
UCLASS()
class MEDIEVALCHARACTERLAB_API UMetaHumanFaceFollowAnimInstance : public UAnimInstance
{
    GENERATED_BODY()

protected:
    FAnimInstanceProxy* CreateAnimInstanceProxy() override { return new FMetaHumanFaceFollowProxy(this); }
    void DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy) override { delete InProxy; }
};
