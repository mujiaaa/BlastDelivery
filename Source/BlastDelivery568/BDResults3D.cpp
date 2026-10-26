#include "BDResults3D.h"
#include "BDAlphaSession.h"
#include "BDVisuals.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "PreviewScene.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SLeafWidget.h"

namespace
{
const FLinearColor BombColor = FLinearColor::FromSRGBColor(FColor(23, 74, 83));
const FLinearColor CreamColor = FLinearColor::FromSRGBColor(FColor(255, 227, 168));
const FLinearColor SparkColor = FLinearColor::FromSRGBColor(FColor(255, 166, 56));
constexpr float StageWidth = 1600.f;
constexpr float Radius = 81.f;
constexpr int32 MaxBodies = 32;
constexpr int32 MaxSparks = 240;

float Noise(int32 Index, int32 Salt)
{
    uint32 V = uint32(Index) * 747796405u + uint32(Salt) * 2891336453u;
    V = ((V >> ((V >> 28u) + 4u)) ^ V) * 277803737u;
    return float((V >> 22u) ^ V) / float(MAX_uint32);
}

struct FResultBomb
{
    UStaticMeshComponent* Body = nullptr;
    UStaticMeshComponent* Cap = nullptr;
    UStaticMeshComponent* Wick = nullptr;
    UStaticMeshComponent* Ember = nullptr;
    FVector Position = FVector::ZeroVector;
    FVector Velocity = FVector::ZeroVector;
    FQuat Rotation = FQuat::Identity;
    FVector Spin = FVector::ZeroVector;
    float Age = 0.f;
    float Fuse = 0.f;
    float FuseDuration = 1.f;
    bool bActive = false;
    bool bLanded = false;
};

struct FResultSpark
{
    FVector Position;
    FVector Velocity;
    float Age = 0.f;
    float Life = .45f;
    float Size = 8.f;
};

class FResultScene : public FGCObject
{
public:
    explicit FResultScene(int32 InCount)
    {
        // Extremely large usage counts are represented by evenly distributed batches;
        // the recorded count in the results UI remains exact. No unbounded actors,
        // simulation loops, or mandatory waiting are tied to the number of throws.
        Count = FMath::Clamp(InCount, 0, 160);
        SpawnInterval = Count ? FMath::Clamp(3.f / Count, .035f, .16f) : .1f;
        UMaterialInterface* CompositeBase = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Game/AlphaLook/M_AlphaResults3D.M_AlphaResults3D"));
        if (!CompositeBase || Count == 0) return;

        Scene = MakeUnique<FPreviewScene>(FPreviewScene::ConstructionValues()
            .SetEditor(false).SetTransactional(false).SetCreatePhysicsScene(false)
            .ShouldSimulatePhysics(false).AllowAudioPlayback(false)
            .SetForceMipsResident(false).SetCreateDefaultLighting(false));

        auto Light = [this](FRotator Rotation, float Intensity, FLinearColor Color)
        {
            UDirectionalLightComponent* L = NewObject<UDirectionalLightComponent>();
            L->SetMobility(EComponentMobility::Movable);
            L->SetIntensity(Intensity);
            L->SetLightColor(Color);
            L->SetCastShadows(false);
            Scene->AddComponent(L, FTransform(Rotation));
        };
        // Two broad lights give the actual sphere geometry a soft readable highlight.
        Light(FRotator(-48.f, 20.f, 0.f), 3.4f, FLinearColor(1.f, .91f, .77f));
        Light(FRotator(22.f, -110.f, 0.f), 1.5f, FLinearColor(.54f, .87f, 1.f));

        Target = NewObject<UTextureRenderTarget2D>();
        Target->ClearColor = FLinearColor(0, 0, 0, 1);
        Target->RenderTargetFormat = RTF_RGBA16f;
        Target->bAutoGenerateMips = false;
        Target->InitAutoFormat(1280, 720);
        Target->UpdateResourceImmediate(true);
        Composite = UMaterialInstanceDynamic::Create(CompositeBase, GetTransientPackage());
        Composite->SetTextureParameterValue(TEXT("SceneTexture"), Target);

        Capture = NewObject<USceneCaptureComponent2D>();
        Capture->ComponentTags.Add(TEXT("BDResults3D"));
        Capture->ProjectionType = ECameraProjectionMode::Orthographic;
        Capture->OrthoWidth = StageWidth;
        Capture->bAutoCalculateOrthoPlanes = true;
        Capture->CaptureSource = SCS_SceneColorHDR;
        Capture->TextureTarget = Target;
        Capture->bCaptureEveryFrame = false;
        Capture->bCaptureOnMovement = false;
        Capture->bAlwaysPersistRenderingState = false;
        Capture->ShowFlags.SetAtmosphere(false);
        Capture->ShowFlags.SetFog(false);
        Capture->ShowFlags.SetVolumetricFog(false);
        Capture->ShowFlags.SetMotionBlur(false);
        Capture->ShowFlags.SetTemporalAA(false);
        Capture->ShowFlags.SetAntiAliasing(false);
        Capture->ShowFlags.SetBloom(false);
        Capture->ShowFlags.SetDynamicShadows(false);
        Capture->ShowFlags.SetScreenSpaceReflections(false);
        Capture->ShowFlags.SetAmbientOcclusion(false);
        Capture->ShowFlags.SetEyeAdaptation(false);
        Capture->PostProcessSettings.bOverride_AutoExposureMethod = true;
        Capture->PostProcessSettings.AutoExposureMethod = AEM_Manual;
        Capture->PostProcessSettings.bOverride_AutoExposureBias = true;
        Capture->PostProcessSettings.AutoExposureBias = 0;
        Scene->AddComponent(Capture, FTransform(FRotator::ZeroRotator, FVector(-1800, 0, 450)));

        const int32 Capacity = FMath::Min(Count, MaxBodies);
        Bombs.SetNum(Capacity);
        for (FResultBomb& Bomb : Bombs)
        {
            Bomb.Body = Mesh(TEXT("Sphere"), BombColor);
            if (UMaterialInstanceDynamic* M = Cast<UMaterialInstanceDynamic>(Bomb.Body->GetMaterial(0)))
            {
                M->SetScalarParameterValue(TEXT("Roughness"), .28f);
                M->SetScalarParameterValue(TEXT("Metallic"), .18f);
            }
            Bomb.Cap = Mesh(TEXT("Cylinder"), CreamColor);
            Bomb.Wick = Mesh(TEXT("Cylinder"), CreamColor);
            Bomb.Ember = Mesh(TEXT("Sphere"), SparkColor, true);
        }
        SparksMesh = NewObject<UInstancedStaticMeshComponent>();
        BDVisuals::Shape(SparksMesh, TEXT("Sphere"));
        BDVisuals::Tint(SparksMesh, SparkColor, true);
        SparksMesh->SetCastShadow(false);
        Scene->AddComponent(SparksMesh, FTransform::Identity);
        Brush.SetResourceObject(Composite);
        Brush.DrawAs = ESlateBrushDrawType::Image;
        Brush.ImageSize = FVector2D(1280, 720);
    }

    virtual void AddReferencedObjects(FReferenceCollector& Collector) override
    {
        Collector.AddReferencedObject(Target);
        Collector.AddReferencedObject(Composite);
    }
    virtual FString GetReferencerName() const override { return TEXT("BDResults3D.FResultScene"); }
    const FSlateBrush* GetBrush() const { return Composite ? &Brush : nullptr; }

    void Update(float Delta, FVector2D Size)
    {
        if (!Scene || Size.X < 1 || Size.Y < 1 || bFinished) return;
        const float NewHeight = StageWidth * Size.Y / Size.X;
        if (!FMath::IsNearlyEqual(Height, NewHeight, 1.f))
        {
            Height = NewHeight;
            const int32 PixelHeight = FMath::Clamp(FMath::RoundToInt(1280.f * Size.Y / Size.X), 320, 1280);
            Target->ResizeTarget(1280, PixelHeight);
            Capture->SetWorldLocation(FVector(-1800, 0, Height * .5f));
        }
        // Bounded substeps prevent tunnelling through the jar floor at low frame rates.
        const float Frame = FMath::Clamp(Delta, 0.f, .10f);
        const int32 Steps = FMath::Max(1, FMath::CeilToInt(Frame / (1.f / 90.f)));
        for (int32 Step = 0; Step < Steps; ++Step) Simulate(Frame / Steps);
        for (FResultBomb& Bomb : Bombs) UpdateMesh(Bomb);
        SparksMesh->ClearInstances();
        for (const FResultSpark& S : Sparks)
        {
            const float Scale = S.Size * (1 - S.Age / S.Life) / 50.f;
            SparksMesh->AddInstance(FTransform(FQuat::Identity, S.Position, FVector(Scale)));
        }
        // This explicit capture keeps the isolated scene animating while the actual
        // level remains paused. It never runs gameplay actors or changes their forces.
        Capture->CaptureScene();
        if (Spawned >= Count && ActiveBodies() == 0 && Sparks.IsEmpty()) bFinished = true;
    }

private:
    TUniquePtr<FPreviewScene> Scene;
    TObjectPtr<UTextureRenderTarget2D> Target = nullptr;
    TObjectPtr<UMaterialInstanceDynamic> Composite = nullptr;
    // FPreviewScene::Components holds strong TObjectPtr references to all added
    // components (and their mesh/material properties), including these aliases.
    USceneCaptureComponent2D* Capture = nullptr;
    UInstancedStaticMeshComponent* SparksMesh = nullptr;
    FSlateBrush Brush;
    TArray<FResultBomb> Bombs;
    TArray<FResultSpark> Sparks;
    int32 Count = 0;
    int32 Spawned = 0;
    float Elapsed = 0;
    float Height = 900.f;
    float SpawnInterval = .1f;
    bool bFinished = false;

    UStaticMeshComponent* Mesh(const TCHAR* Shape, FLinearColor Color, bool bUnlit = false)
    {
        UStaticMeshComponent* M = NewObject<UStaticMeshComponent>();
        BDVisuals::Shape(M, Shape);
        BDVisuals::Tint(M, Color, bUnlit);
        M->SetCastShadow(false);
        M->SetVisibility(false);
        Scene->AddComponent(M, FTransform::Identity);
        return M;
    }

    int32 ActiveBodies() const
    {
        int32 Active = 0;
        for (const FResultBomb& B : Bombs) Active += B.bActive ? 1 : 0;
        return Active;
    }

    void Spawn(FResultBomb& Bomb)
    {
        const int32 I = Spawned++;
        Bomb.Position = FVector((Noise(I, 8) - .5f) * 75.f,
            (Noise(I, 1) - .5f) * (StageWidth - Radius * 4), Height + Radius * 2);
        Bomb.Velocity = FVector(0, (Noise(I, 4) - .5f) * 180, -90.f);
        Bomb.Rotation = FRotator(Noise(I, 2) * 110 - 55, 0, Noise(I, 3) * 100 - 50).Quaternion();
        Bomb.Spin = FVector((Noise(I, 5) - .5f) * 2.5f, .35f, (Noise(I, 6) - .5f) * .6f);
        Bomb.Age = 0;
        Bomb.FuseDuration = 2.6f + Noise(I, 7) * .9f;
        Bomb.Fuse = Bomb.FuseDuration;
        Bomb.bLanded = false;
        Bomb.bActive = true;
    }

    void Burst(FResultBomb& Bomb)
    {
        Bomb.bActive = false;
        for (int32 I = 0; I < 12 && Sparks.Num() < MaxSparks; ++I)
        {
            const float Angle = I * 2 * PI / 12.f + Bomb.Age;
            FResultSpark S;
            S.Position = Bomb.Position;
            S.Velocity = FVector((Noise(I, Spawned + 29) - .5f) * 200,
                FMath::Cos(Angle) * (210 + Noise(I, 22) * 180),
                FMath::Sin(Angle) * (210 + Noise(I, 23) * 180) + 90);
            S.Life = .35f + Noise(I, 24) * .35f;
            S.Size = 7.f + Noise(I, 25) * 8.f;
            Sparks.Add(S);
        }
        // A small local bump keeps the pile playful, without screen shake or smoke
        // obscuring the stars and buttons. Only presentation bodies can be affected.
        for (FResultBomb& Other : Bombs)
        {
            if (!Other.bActive) continue;
            const FVector Difference = Other.Position - Bomb.Position;
            const float Distance = Difference.Size();
            if (Distance < Radius * 4)
                Other.Velocity += Difference.GetSafeNormal() * 105.f * (1 - Distance / (Radius * 4));
        }
    }

    void Simulate(float Delta)
    {
        Elapsed += Delta;
        if (Spawned < Count && Elapsed >= .12f + Spawned * SpawnInterval)
        {
            for (FResultBomb& Bomb : Bombs)
                if (!Bomb.bActive) { Spawn(Bomb); break; }
        }
        for (FResultBomb& Bomb : Bombs)
        {
            if (!Bomb.bActive) continue;
            Bomb.Age += Delta;
            Bomb.Velocity.Z -= 1500.f * Delta;
            Bomb.Velocity *= FMath::Exp(-.16f * Delta);
            Bomb.Position += Bomb.Velocity * Delta;
            Bomb.Position.X = FMath::Clamp(Bomb.Position.X, -50., 50.);
            const float Wall = StageWidth * .5f - Radius - 8;
            if (FMath::Abs(Bomb.Position.Y) > Wall)
            {
                Bomb.Position.Y = FMath::Clamp(Bomb.Position.Y, -double(Wall), double(Wall));
                Bomb.Velocity.Y *= -.55f;
            }
            if (Bomb.Position.Z < Radius + 8)
            {
                Bomb.Position.Z = Radius + 8;
                Bomb.Velocity.Z = FMath::Abs(Bomb.Velocity.Z) < 45 ? 0 : FMath::Abs(Bomb.Velocity.Z) * .43f;
                Bomb.Velocity.Y *= FMath::Exp(-3.f * Delta);
                Bomb.Spin.X = -Bomb.Velocity.Y / Radius;
                Bomb.Spin.Y *= FMath::Exp(-4.f * Delta);
                Bomb.Spin.Z *= FMath::Exp(-4.f * Delta);
                Bomb.bLanded = true;
            }
            const float AngularSpeed = Bomb.Spin.Size();
            if (AngularSpeed > .001f)
                Bomb.Rotation = (FQuat(Bomb.Spin / AngularSpeed, AngularSpeed * Delta) * Bomb.Rotation).GetNormalized();
            // The wick burns during the whole descent. Its lifetime leaves a short
            // settling beat at the bottom before each staggered burst.
            Bomb.Fuse -= Delta;
            if (Bomb.Fuse <= 0 || Bomb.Age > 5.5f) Burst(Bomb);
        }
        for (int32 Pass = 0; Pass < 2; ++Pass)
            for (int32 I = 0; I < Bombs.Num(); ++I)
                for (int32 J = I + 1; J < Bombs.Num(); ++J)
                {
                    FResultBomb& A = Bombs[I]; FResultBomb& B = Bombs[J];
                    if (!A.bActive || !B.bActive) continue;
                    FVector Difference = B.Position - A.Position;
                    const float Distance = Difference.Size();
                    if (Distance >= Radius * 2 || Distance < .01f) continue;
                    // Constrain only depth; contacts retain the sideways/vertical
                    // sphere normal so the visible pile actually rolls and settles.
                    Difference.X = 0;
                    const FVector Normal = Difference.GetSafeNormal(UE_SMALL_NUMBER, FVector(0, 0, 1));
                    const FVector Correction = Normal * (Radius * 2 - Distance) * .5f;
                    A.Position -= Correction; B.Position += Correction;
                    const float Approach = FVector::DotProduct(B.Velocity - A.Velocity, Normal);
                    if (Approach < 0)
                    {
                        const FVector Impulse = Normal * (-Approach * .62f);
                        A.Velocity -= Impulse; B.Velocity += Impulse;
                        A.Spin.X += Normal.Y * .15f; B.Spin.X -= Normal.Y * .15f;
                    }
                }
        for (int32 I = Sparks.Num() - 1; I >= 0; --I)
        {
            FResultSpark& S = Sparks[I];
            S.Age += Delta;
            S.Velocity.Z -= 350.f * Delta;
            S.Position += S.Velocity * Delta;
            if (S.Age >= S.Life) Sparks.RemoveAtSwap(I);
        }
    }

    void UpdateMesh(FResultBomb& Bomb)
    {
        Bomb.Body->SetVisibility(Bomb.bActive);
        Bomb.Cap->SetVisibility(Bomb.bActive);
        Bomb.Wick->SetVisibility(Bomb.bActive);
        Bomb.Ember->SetVisibility(Bomb.bActive);
        if (!Bomb.bActive) return;
        const float Remaining = FMath::Clamp(Bomb.Fuse / Bomb.FuseDuration, 0.f, 1.f);
        const float WickLength = 8 + 45 * Remaining;
        const auto Transform = [&Bomb](FVector Offset, FVector Scale)
        { return FTransform(Bomb.Rotation, Bomb.Position + Bomb.Rotation.RotateVector(Offset), Scale); };
        Bomb.Body->SetWorldTransform(Transform(FVector::ZeroVector, FVector(Radius / 50.f)));
        Bomb.Cap->SetWorldTransform(Transform(FVector(0, 0, Radius - 2), FVector(.48f, .48f, .22f)));
        Bomb.Wick->SetWorldTransform(Transform(FVector(0, 0, Radius + 9 + WickLength * .5f), FVector(.085f, .085f, WickLength / 100.f)));
        const float Pulse = 1.f + FMath::Sin(Bomb.Age * 35) * .2f;
        Bomb.Ember->SetWorldTransform(Transform(FVector(0, 0, Radius + 9 + WickLength), FVector(.14f * Pulse)));
    }
};

class SAlphaResultsBombRain : public SLeafWidget
{
public:
    virtual ~SAlphaResultsBombRain() override
    {
#if WITH_DEV_AUTOMATION_TESTS
        if (GIsAutomationTesting)
            UE_LOG(LogTemp, Display, TEXT("BD Results3D widget destroyed: revision=%d sessionRevision=%d screen=%d"),
                Revision, Session.IsValid() ? Session->GetResultsRevision() : -1,
                Session.IsValid() ? int32(Session->GetScreen()) : -1);
#endif
    }
    SLATE_BEGIN_ARGS(SAlphaResultsBombRain) : _Session(nullptr) {}
        SLATE_ARGUMENT(UBDAlphaSession*, Session)
    SLATE_END_ARGS()
    void Construct(const FArguments& Args)
    {
        Session = Args._Session;
        SetCanTick(true);
        SetVisibility(EVisibility::HitTestInvisible);
        SetClipping(EWidgetClipping::ClipToBounds);
        SetTag(TEXT("AlphaResults.BombRain"));
    }
    virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
    virtual void Tick(const FGeometry& Geometry, double Time, float Delta) override
    {
        SLeafWidget::Tick(Geometry, Time, Delta);
        if (!Session.IsValid()) return;
        if (Revision != Session->GetResultsRevision())
        {
            Revision = Session->GetResultsRevision();
#if WITH_DEV_AUTOMATION_TESTS
            if (GIsAutomationTesting)
                UE_LOG(LogTemp, Display, TEXT("BD Results3D scene created: revision=%d count=%d size=%s"),
                    Revision, Session->GetResultBombsUsed(), *Geometry.GetLocalSize().ToString());
#endif
            Scene = MakeUnique<FResultScene>(Session->GetResultBombsUsed());
        }
        if (Scene) Scene->Update(Delta, Geometry.GetLocalSize());
        Invalidate(EInvalidateWidgetReason::Paint);
    }
    virtual int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&,
        FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle&, bool) const override
    {
        if (Scene && Scene->GetBrush())
            FSlateDrawElement::MakeBox(Elements, ++Layer, G.ToPaintGeometry(), Scene->GetBrush(),
                ESlateDrawEffect::None, FLinearColor::White);
        return Layer;
    }
private:
    TWeakObjectPtr<UBDAlphaSession> Session;
    TUniquePtr<FResultScene> Scene;
    int32 Revision = -1;
};
}

TSharedRef<SWidget> BDResults3D::BombRain(UBDAlphaSession* Session)
{
    return SNew(SAlphaResultsBombRain).Session(Session);
}
