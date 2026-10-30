#include "BDCameraFeedback.h"
#include "BDCharacter.h"
#include "BDGameMode.h"
#include "BDBomb.h"
#include "BDCrate.h"
#include "BDPuzzleActors.h"
#include "BDPlayerController.h"
#include "BDAlphaLook.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "SceneView.h"

namespace
{
bool IsWallVisual(UStaticMeshComponent* Mesh)
{
    AActor* Actor=Mesh ? Mesh->GetOwner() : nullptr;
    if (!Actor || !Mesh->GetStaticMesh() || Actor->IsA<APawn>() || Actor->IsA<ABDBomb>()
        || Actor->IsA<ABDCrate>() || Actor->IsA<ABDGoal>()) return false;
    if (Actor->IsA<ABDBarrier>() || Actor->ActorHasTag(TEXT("AirportHardWall"))) return true;
    FString Identity=Actor->GetName()+TEXT(" ")+Mesh->GetName();
    for (FName Tag:Actor->Tags) Identity+=TEXT(" ")+Tag.ToString();
#if WITH_EDITOR
    Identity+=TEXT(" ")+Actor->GetActorLabel();
#endif
    if (Identity.Contains(TEXT("wall")) || Identity.Contains(TEXT("boundary"))
        || Identity.Contains(TEXT("building"))) return true;
    // Saved tutorial/Jungle walls may have generic actor names. The wall
    // material plus a tall footprint identifies architecture, not floor tiles.
    if (Mesh->Bounds.BoxExtent.Z>35.f)
        for (int32 I=0;I<Mesh->GetNumMaterials();++I)
            if (const auto* M=Mesh->GetMaterial(I))
                if (M->GetName().Contains(TEXT("_Wall")) || M->GetName().Contains(TEXT("_Stone"))) return true;
    return false;
}
bool CrossesVisibleMesh(UStaticMeshComponent* Mesh,const FVector& Start,const FVector& End)
{
    // Visible masonry often has no collision, while the hidden barrier extends
    // far above it. Test the visible mesh's oriented bounds, never that collider.
    const FTransform Transform=Mesh->GetComponentTransform();
    const FVector A=Transform.InverseTransformPosition(Start), B=Transform.InverseTransformPosition(End);
    const FBox Bounds=Mesh->GetStaticMesh()->GetBoundingBox();
    return FMath::LineBoxIntersection(Bounds,A,B,B-A);
}
}

UBDCameraFeedback::UBDCameraFeedback() { PrimaryComponentTick.bCanEverTick=false; }
void UBDCameraFeedback::EndPlay(const EEndPlayReason::Type Reason)
{
    ResetPresentation();
    Super::EndPlay(Reason);
}
void UBDCameraFeedback::ClearLens()
{
    if (ActiveCamera.IsValid())
    {
        auto* C=ActiveCamera->GetCameraComponent();
        C->ClearAdditiveOffset();
        C->SetOrthoWidth(BaseWidth);
        C->SetFieldOfView(BaseFieldOfView);
    }
}
void UBDCameraFeedback::ResetPresentation()
{
    ClearLens(); ActiveCamera.Reset();
    for (auto& Wall:FadedWalls) RestoreWall(Wall);
    FadedWalls.Reset(); Candidates.Reset();
    ZoomFraction=ShakeRemaining=ShakeStrength=0.f;
    ScanCountdown=CandidatesCountdown=0.f;
}
void UBDCameraFeedback::NotifyExplosion(const FVector& Position,float Radius,float Strength)
{
    const auto* PC=Cast<ABDPlayerController>(GetOwner());
    const auto* Game=GetWorld() ? GetWorld()->GetAuthGameMode<ABDGameMode>() : nullptr;
    const APawn* Pawn=PC ? PC->GetPawn() : nullptr;
    if (!Game || !Game->GetPhysicsSettings().bCameraShake || !Pawn || PC->IsPaused()) return;
    const float Reach=FMath::Max(850.f,Radius*3.f);
    const float Nearness=FMath::Clamp(1.f-FVector::Distance(Position,Pawn->GetActorLocation())/Reach,0.f,1.f);
    const float Amount=FMath::Clamp(Nearness*FMath::Clamp(Strength,.15f,1.5f),0.f,1.f);
    if (Amount<=.01f) return;
    // Chains can refresh the brief pulse, but cannot stack displacement.
    ShakeStrength=FMath::Max(ShakeStrength,Amount);
    ShakeRemaining=.26f;
}
void UBDCameraFeedback::Update(float Dt,ACameraActor* Camera,ABDCharacter* Player,float Ortho,float FOV,bool bGameplay)
{
    if (!Camera) { ResetPresentation(); return; }
    if (ActiveCamera.Get()!=Camera) { ResetPresentation(); ActiveCamera=Camera; }
    BaseWidth=Ortho; BaseFieldOfView=FOV;
    auto* C=Camera->GetCameraComponent();
    C->ClearAdditiveOffset();
    const auto* Game=GetWorld()->GetAuthGameMode<ABDGameMode>();
    const FBDPhysicsSettings Settings=Game ? Game->GetPhysicsSettings() : FBDPhysicsSettings();
    float Desired=0.f;
    if (bGameplay && Player && !Player->IsRecovering() && Settings.bChargeCameraZoom)
        if (const auto* Bomb=Game ? Game->GetBombForPlayer(Player) : nullptr)
            if (Bomb->IsHeld() && !Bomb->IsBanana()) Desired=.2f+.8f*Bomb->GetChargeFraction();
    ZoomFraction=FMath::FInterpTo(ZoomFraction,Desired,Dt,Desired>ZoomFraction ? 7.f : 5.f);
    if (ZoomFraction<.0001f) ZoomFraction=0.f;
    C->SetOrthoWidth(BaseWidth*(1.f-.055f*ZoomFraction));
    C->SetFieldOfView(BaseFieldOfView-3.5f*ZoomFraction);
    Phase+=Dt;
    if (!bGameplay || !Settings.bCameraShake) ShakeRemaining=ShakeStrength=0.f;
    if (ShakeRemaining>0.f)
    {
        ShakeRemaining=FMath::Max(0.f,ShakeRemaining-Dt);
        const float Envelope=FMath::Square(ShakeRemaining/.26f)*ShakeStrength;
        const float A=FMath::Sin(Phase*91.f), B=FMath::Sin(Phase*117.f+.8f);
        C->AddAdditiveOffset(FTransform(FRotator(A*.16f*Envelope,0.f,B*.12f*Envelope),
            FVector(0.f,A*2.2f*Envelope,B*1.6f*Envelope)),0.f);
        if (ShakeRemaining<=0.f) ShakeStrength=0.f;
    }
    UpdateOcclusion(Dt,Camera,Player,bGameplay && Settings.bOcclusionFade);
}
bool UBDCameraFeedback::DeprojectStableScreenPosition(const FVector2D& Pixel,FVector& Origin,FVector& Direction) const
{
    auto* PC=Cast<ABDPlayerController>(GetOwner());
    auto* LP=PC ? PC->GetLocalPlayer() : nullptr;
    if (!LP || !LP->ViewportClient || !LP->ViewportClient->Viewport || !ActiveCamera.IsValid()) return false;
    FSceneViewProjectionData Data;
    if (!LP->GetProjectionData(LP->ViewportClient->Viewport,Data)) return false;
    FMinimalViewInfo View;
    ActiveCamera->GetCameraComponent()->GetCameraView(0.f,View);
    View.Location=ActiveCamera->GetActorLocation();
    View.Rotation=ActiveCamera->GetActorRotation();
    View.OrthoWidth=BaseWidth; View.FOV=BaseFieldOfView;
    Data.ViewOrigin=View.Location;
    Data.ViewRotationMatrix=FInverseRotationMatrix(View.Rotation)*FMatrix(
        FPlane(0,0,1,0),FPlane(1,0,0,0),FPlane(0,1,0,0),FPlane(0,0,0,1));
    FMinimalViewInfo::CalculateProjectionMatrixGivenView(View,AspectRatio_MaintainXFOV,LP->ViewportClient->Viewport,Data);
    FSceneView::DeprojectScreenToWorld(Pixel,Data.GetConstrainedViewRect(),Data.ComputeViewProjectionMatrix().InverseFast(),Origin,Direction);
    return true;
}
void UBDCameraFeedback::RestoreWall(FBDFadedWall& Wall)
{
    if (!Wall.Mesh.IsValid()) return;
    for (int32 I=0;I<Wall.Originals.Num();++I)
        if (Wall.Fades.IsValidIndex(I) && Wall.Mesh->GetMaterial(I)==Wall.Fades[I]) Wall.Mesh->SetMaterial(I,Wall.Originals[I]);
}
void UBDCameraFeedback::UpdateOcclusion(float Dt,ACameraActor* Camera,ABDCharacter* Player,bool bEnabled)
{
    ScanCountdown-=Dt; CandidatesCountdown-=Dt;
    if (ScanCountdown<=0.f || !bEnabled)
    {
        ScanCountdown=.08f;
        for (auto& Wall:FadedWalls) Wall.bOccluding=false;
        if (bEnabled && Player && !Player->IsRecovering())
        {
            if (CandidatesCountdown<=0.f)
            {
                CandidatesCountdown=1.f; Candidates.Reset();
                for (TActorIterator<AActor> It(GetWorld());It;++It)
                {
                    TInlineComponentArray<UStaticMeshComponent*> Meshes(*It);
                    for (auto* Mesh:Meshes) if (IsWallVisual(Mesh)) Candidates.Add(Mesh);
                }
            }
            const float Size=Player->GetActorScale3D().GetAbsMax();
            const FVector Body=Player->GetActorLocation()+FVector(0,0,20.f*Size);
            const FVector Right=Camera->GetActorRightVector();
            const bool bOrtho=Camera->GetCameraComponent()->ProjectionMode==ECameraProjectionMode::Orthographic;
            for (const auto& Candidate:Candidates)
            {
                auto* Mesh=Candidate.Get();
                if (!Mesh || !Mesh->IsVisible() || Mesh->bHiddenInGame || Mesh->GetOwner()->IsHidden()) continue;
                bool bBlocks=false;
                for (float Side:{-1.f,0.f,1.f})
                {
                    const FVector Target=Body+Right*(Side*24.f*Size);
                    const FVector Start=bOrtho ? Target-Camera->GetActorForwardVector()*5000.f : Camera->GetActorLocation();
                    if (CrossesVisibleMesh(Mesh,Start,Target)) { bBlocks=true; break; }
                }
                if (!bBlocks) continue;
                auto* State=FadedWalls.FindByPredicate([Mesh](const FBDFadedWall& W){return W.Mesh.Get()==Mesh;});
                if (!State)
                {
                    auto* Material=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/AlphaLook/M_AlphaOcclusion.M_AlphaOcclusion"));
                    if (!Material) continue;
                    FBDFadedWall New; New.Mesh=Mesh;
                    for (int32 I=0;I<Mesh->GetNumMaterials();++I)
                    {
                        auto* Original=Mesh->GetMaterial(I); New.Originals.Add(Original);
                        auto* Fade=UMaterialInstanceDynamic::Create(Material,this);
                        FLinearColor Color(.22f,.28f,.30f);
                        if (Original && !Original->GetVectorParameterValue(FMaterialParameterInfo(TEXT("Color")),Color))
                        {
                            const FString Name=Original->GetName();
                            if (Name.Contains(TEXT("Stone"))) Color=BDAlphaLook::Color(TEXT("Stone"));
                            else if (Name.Contains(TEXT("Gate"))) Color=BDAlphaLook::Color(TEXT("Gate"));
                            else if (Name.Contains(TEXT("Wall"))) Color=BDAlphaLook::Color(TEXT("Wall"));
                        }
                        Fade->SetVectorParameterValue(TEXT("Color"),Color);
                        Fade->SetScalarParameterValue(TEXT("Opacity"),1.f);
                        Fade->SetScalarParameterValue(TEXT("WorldBottom"),Player->GetSpawnFloorHeight());
                        Fade->SetScalarParameterValue(TEXT("FadeHeight"),24.f);
                        New.Fades.Add(Fade); Mesh->SetMaterial(I,Fade);
                    }
                    State=&FadedWalls.Add_GetRef(MoveTemp(New));
                }
                State->bOccluding=true;
            }
        }
    }
    for (int32 I=FadedWalls.Num()-1;I>=0;--I)
    {
        auto& Wall=FadedWalls[I];
        Wall.Opacity=FMath::FInterpTo(Wall.Opacity,Wall.bOccluding ? .16f : 1.f,Dt,9.f);
        for (UMaterialInstanceDynamic* Fade:Wall.Fades) if (Fade) Fade->SetScalarParameterValue(TEXT("Opacity"),Wall.Opacity);
        if (!Wall.Mesh.IsValid() || (!Wall.bOccluding && Wall.Opacity>.995f))
        { RestoreWall(Wall); FadedWalls.RemoveAtSwap(I); }
    }
}
