#include "BDPlayerController.h"
#include "BDCharacter.h"
#include "BDBomb.h"
#include "BDGameMode.h"
#include "BDAirport.h"
#include "BDMirrorLab.h"
#include "BDCrate.h"
#include "BDPuzzleActors.h"
#include "Components/StaticMeshComponent.h"
#include "BDAlphaSession.h"
#include "BDAlphaUI.h"
#include "BDAlphaViewportClient.h"
#include "BDLocalMultiplayer.h"
#include "BDCameraFeedback.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWeakWidget.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "EngineUtils.h"
#include "Engine/GameViewportClient.h"
#include "Kismet/GameplayStatics.h"
#include "InputKeyEventArgs.h"

ABDPlayerController::ABDPlayerController()
{
    bShowMouseCursor = true;
    bAutoManageActiveCameraTarget = false;
    PrimaryActorTick.bTickEvenWhenPaused = true;
    LocalMultiplayer=CreateDefaultSubobject<UBDLocalMultiplayer>(TEXT("LocalGamepads"));
    CameraFeedback=CreateDefaultSubobject<UBDCameraFeedback>(TEXT("CameraReadability"));
}
void ABDPlayerController::BeginPlay()
{
    Super::BeginPlay();
    for (TActorIterator<ACameraActor> It(GetWorld()); It; ++It)
        if (It->ActorHasTag(TEXT("TutorialCamera"))) { RoomCamera = *It; break; }
    if (RoomCamera)
    {
        // Apply this to the saved map's camera too; no map regeneration is required.
        const FRotator Rotation(OverheadPitch, -90.f, 0.f);
        RoomCamera->SetActorLocationAndRotation(ViewCenter - Rotation.Vector() * CameraDistance, Rotation);
        UCameraComponent* Camera = RoomCamera->GetCameraComponent();
        Camera->SetProjectionMode(ECameraProjectionMode::Orthographic);
        Camera->SetConstraintAspectRatio(false);
        Camera->bOverrideAspectRatioAxisConstraint = true;
        Camera->SetAspectRatioAxisConstraint(AspectRatio_MaintainXFOV);
        Camera->SetAutoCalculateOrthoPlanes(false);
        Camera->SetUpdateOrthoPlanes(false);
        Camera->SetOrthoNearClipPlane(1.f);
        Camera->SetOrthoFarClipPlane(6000.f);
        UpdateCameraFraming();
        SetViewTarget(RoomCamera);
    }
    FInputModeGameOnly Mode;
    Mode.SetConsumeCaptureMouseDown(false);
    SetInputMode(Mode);
    if (GetWorld()->GetGameViewport())
    {
        // NoCapture skips ordinary mouse-down dispatch once the initial capture is
        // released. Temporary capture forwards each left-button hold and release.
        GetWorld()->GetGameViewport()->SetMouseCaptureMode(EMouseCaptureMode::CaptureDuringMouseDown);
        GetWorld()->GetGameViewport()->SetMouseLockMode(EMouseLockMode::DoNotLock);
        GetWorld()->GetGameViewport()->SetHideCursorDuringCapture(false);
    }
    if (auto* Session=GetGameInstance<UBDAlphaSession>())
    {
        if (IsLocalController() && GetWorld()->GetGameViewport())
        {
            AlphaWidget=BDAlphaUI::Create(Session);
            ViewportWidget=SNew(SWeakWidget).PossiblyNullContent(AlphaWidget.ToSharedRef());
            GetWorld()->GetGameViewport()->AddViewportWidgetContent(ViewportWidget.ToSharedRef(),100);
        }
        Session->OnLevelReady();
    }
}
void ABDPlayerController::EndPlay(const EEndPlayReason::Type Reason)
{
    CameraFeedback->ResetPresentation();
    if (FirstPersonHiddenPawn.IsValid()) HiddenActors.Remove(FirstPersonHiddenPawn.Get());
    FirstPersonHiddenPawn.Reset();
    if (ViewportWidget.IsValid() && GetWorld() && GetWorld()->GetGameViewport())
        GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(ViewportWidget.ToSharedRef());
    ViewportWidget.Reset(); AlphaWidget.Reset();
    Super::EndPlay(Reason);
}
void ABDPlayerController::RefreshAlphaInput()
{
    const auto* Session=GetGameInstance<UBDAlphaSession>();
    const bool bMouseLook=CameraViewIndex!=0 && !IsPaused()
        && (!Session || (Session->GetScreen()==EBDAlphaScreen::Playing && !Session->IsTuningVisible()));
    if (bMouseLook)
    {
        // Relative look needs capture even when no mouse button is held. Hide
        // and capture only in the experimental views; G and menus release it.
        bShowMouseCursor=false;
        FInputModeGameOnly Mode;
        Mode.SetConsumeCaptureMouseDown(false);
        SetInputMode(Mode);
        return;
    }
    bShowMouseCursor=true;
    FInputModeGameAndUI Mode;
    Mode.SetHideCursorDuringCapture(false);
    Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
    SetInputMode(Mode);
    if (Session)
        if ((Session->GetScreen()==EBDAlphaScreen::Playing || Session->GetScreen()==EBDAlphaScreen::MainMenu) && FSlateApplication::IsInitialized())
            FSlateApplication::Get().SetAllUserFocusToGameViewport();
}
void ABDPlayerController::SetupInputComponent()
{
    Super::SetupInputComponent();
    InputComponent->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &ABDPlayerController::LeftPressed);
    InputComponent->BindKey(EKeys::LeftMouseButton, IE_DoubleClick, this, &ABDPlayerController::LeftPressed);
    InputComponent->BindKey(EKeys::LeftMouseButton, IE_Released, this, &ABDPlayerController::LeftReleased).bExecuteWhenPaused = true;
    InputComponent->BindKey(EKeys::RightMouseButton, IE_Pressed, this, &ABDPlayerController::PressBomb);
    InputComponent->BindKey(EKeys::RightMouseButton, IE_DoubleClick, this, &ABDPlayerController::PressBomb);
    InputComponent->BindKey(EKeys::RightMouseButton, IE_Released, this, &ABDPlayerController::ReleaseBomb).bExecuteWhenPaused = true;
    InputComponent->BindKey(EKeys::C, IE_Pressed, this, &ABDPlayerController::CycleCameraView);
    InputComponent->BindKey(EKeys::One, IE_Pressed, this, &ABDPlayerController::SelectTimedBomb);
    InputComponent->BindKey(EKeys::Two, IE_Pressed, this, &ABDPlayerController::SelectImpactBomb);
    InputComponent->BindKey(EKeys::Three, IE_Pressed, this, &ABDPlayerController::SelectRemoteBomb);
    InputComponent->BindKey(EKeys::Escape, IE_Pressed, this, &ABDPlayerController::TogglePause).bExecuteWhenPaused = true;
    InputComponent->BindKey(EKeys::R, IE_Pressed, this, &ABDPlayerController::Restart).bExecuteWhenPaused = true;
    InputComponent->BindKey(EKeys::Backslash,IE_Pressed,this,&ABDPlayerController::DebugComplete);
    InputComponent->BindKey(EKeys::E,IE_Pressed,this,&ABDPlayerController::AirportEngine);
    InputComponent->BindKey(EKeys::H, IE_Pressed, this, &ABDPlayerController::ToggleHUD);
    InputComponent->BindKey(EKeys::Gamepad_Special_Right,IE_Pressed,this,&ABDPlayerController::TogglePause).bExecuteWhenPaused=true;
    InputComponent->BindKey(EKeys::Gamepad_FaceButton_Right,IE_Pressed,this,&ABDPlayerController::GamepadBack).bExecuteWhenPaused=true;
}
bool ABDPlayerController::InputKey(const FInputKeyEventArgs& Params)
{
    if (Params.Key==EKeys::MouseScrollUp || Params.Key==EKeys::MouseScrollDown)
    {
        // SceneViewport emits both wheel edges with amount=1 in the same frame.
        // UE treats these keys as ButtonAxis, so buffered bindings can duplicate
        // the first notch and then see repeats instead of subsequent presses.
        // Consume each physical press once; the accompanying release/axis must
        // not adjust the bomb again.
        if (Params.Event==IE_Pressed)
            AdjustBombSize(Params.Key==EKeys::MouseScrollUp ? 1.f : -1.f);
        return true;
    }
    if (Params.Key==EKeys::F8 && GetWorld() && GetWorld()->GetAuthGameMode<ABDAlphaAirportGameMode>())
    {
        if (Params.Event==IE_Pressed) ToggleAirportDemo();
        return true;
    }
    if (Params.Key==EKeys::G)
    {
        // UI focus/input-mode changes can make PlayerInput synthesize a new
        // press from a repeat. Handle this shortcut before that buffered path.
        if (Params.Event==IE_Pressed) ToggleTuning();
        return true;
    }
    return Super::InputKey(Params);
}

void ABDPlayerController::PlayerTick(float DeltaSeconds)
{
    Super::PlayerTick(DeltaSeconds);
    UpdateCameraFraming();
    if (auto* Session=GetGameInstance<UBDAlphaSession>())
    {
        if (Session->GetScreen()==EBDAlphaScreen::MainMenu && CameraViewIndex!=0) RestoreOverheadCamera();
        const auto* Game=GetWorld()->GetAuthGameMode<ABDGameMode>();
        if (Game && Game->bCompleted) Session->ShowResults();
        if (Session->GetScreen()!=EBDAlphaScreen::Playing && Session->GetScreen()!=EBDAlphaScreen::MainMenu)
        { UpdateCameraPresentation(DeltaSeconds,false); return; }
    }
    if (IsPaused()) { UpdateCameraPresentation(DeltaSeconds,false); return; }
    auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>();
    auto* Courier = Cast<ABDCharacter>(GetPawn());
    if (!Courier || !Mode || !Mode->IsGameplayInputAllowed())
    { UpdateCameraPresentation(DeltaSeconds,false); return; }
    const FVector2D Input((IsInputKeyDown(EKeys::D) ? 1.f : 0.f) - (IsInputKeyDown(EKeys::A) ? 1.f : 0.f),
                          (IsInputKeyDown(EKeys::S) ? 1.f : 0.f) - (IsInputKeyDown(EKeys::W) ? 1.f : 0.f));
    if (CameraViewIndex==0)
    {
        Courier->MoveInRoom(Input);
        UpdateMouseAim(Courier);
    }
    else
    {
        // Absolute cursor-to-floor aiming feeds back into a camera attached to
        // that same heading. Relative mouse look avoids that feedback loop.
        float MouseX=0.f, MouseY=0.f;
        if (!bShowMouseCursor) GetInputMouseDelta(MouseX,MouseY);
        const FRotator Heading(0.f,Courier->GetActorRotation().Yaw+MouseX*.18f,0.f);
        Courier->FacePoint(Courier->GetActorLocation()+Heading.Vector());
        const FVector Movement=Courier->GetActorRightVector()*Input.X-Courier->GetActorForwardVector()*Input.Y;
        Courier->MoveInRoom(FVector2D(Movement.X,Movement.Y));
        UpdateExperimentalCamera(Courier);
    }
    // Reconcile a release during pause or a focus change without advancing the fuse.
    if (bLeftBombButtonDown && !IsInputKeyDown(EKeys::LeftMouseButton)) LeftReleased();
    if (bMirrorBaseClickDown && !IsInputKeyDown(EKeys::LeftMouseButton)) bMirrorBaseClickDown=false;
    if (bBombButtonDown && !IsInputKeyDown(EKeys::RightMouseButton)) ReleaseBomb();
    const auto* Session=GetGameInstance<UBDAlphaSession>();
    UpdateCameraPresentation(DeltaSeconds,!Session || Session->GetScreen()==EBDAlphaScreen::Playing);
}
void ABDPlayerController::UpdateCameraPresentation(float DeltaSeconds,bool bGameplay)
{
    // Paused worlds may supply zero delta time. Restore explicitly so opening
    // a menu cannot leave a shaken lens or transparent scenery frozen behind it.
    if (!bGameplay) { CameraFeedback->ResetPresentation(); return; }
    ACameraActor* Camera=CameraViewIndex==0 ? RoomCamera.Get() : ExperimentalCamera.Get();
    const float Width=RoomCamera ? RoomCamera->GetCameraComponent()->OrthoWidth : 3000.f;
    CameraFeedback->Update(DeltaSeconds,Camera,Cast<ABDCharacter>(GetPawn()),Width,
        CameraViewIndex==2 ? 90.f : 75.f,bGameplay);
}
void ABDPlayerController::NotifyExplosionFeedback(const FVector& Center,float Radius,float Strength)
{
    const auto* Session=GetGameInstance<UBDAlphaSession>();
    if (!Session || Session->GetScreen()==EBDAlphaScreen::Playing)
        CameraFeedback->NotifyExplosion(Center,Radius,Strength);
}
void ABDPlayerController::UpdateCameraFraming()
{
    if (!RoomCamera) return;
    RoomCamera->GetCameraComponent()->SetOrthoWidth(GetBaseViewWidth());
}
float ABDPlayerController::GetBaseViewWidth() const
{
    int32 W=0, H=0;
    GetViewportSize(W,H);
    const float Aspect = W > 0 && H > 0 ? float(W)*UBDAlphaViewportClient::PlayfieldFraction(GetWorld(),W,H)/H : 16.f/9.f;
    return FMath::Max(MinimumViewWidth, MinimumViewHeight * Aspect);
}
void ABDPlayerController::UpdateMouseAim(ABDCharacter* Courier)
{
    if (CameraViewIndex!=0) return;
    // Intersect the cursor ray with the character's horizontal aiming plane.
    // This stays aligned with its on-screen position at any camera pitch/height,
    // including a blast jump, and avoids aiming at the invisible tall wall colliders.
    FVector RayStart=FVector::ZeroVector, RayDirection=FVector::ZeroVector;
    float MouseX=0.f, MouseY=0.f;
    const bool bStable=GetMousePosition(MouseX,MouseY)
        && CameraFeedback->DeprojectStableScreenPosition(FVector2D(MouseX,MouseY),RayStart,RayDirection);
    if ((bStable || DeprojectMousePositionToWorld(RayStart,RayDirection)) && FMath::Abs(RayDirection.Z) > SMALL_NUMBER)
    {
        const float Distance = (Courier->GetActorLocation().Z - RayStart.Z) / RayDirection.Z;
        if (Distance >= 0.f) Courier->FacePoint(RayStart + Distance * RayDirection);
    }
}
void ABDPlayerController::PressBomb()
{
    if (!CanUseExperimentInput() || bBombButtonDown) return;
    auto* Courier=Cast<ABDCharacter>(GetPawn());
    auto* Game=GetWorld()->GetAuthGameMode<ABDGameMode>();
    if (!Courier || !Game) return;
    bBombButtonDown=true;
    // Safe, unarmed impact/remote bombs can be put away before throwing.
    // A timed bomb cannot be defused by cancelling its burning fuse.
    if (Game->CancelHeldBomb(Courier))
    {
        bLeftBombButtonDown=false;
        return;
    }
    Game->DetonateRemoteBombs(Courier);
}
void ABDPlayerController::ReleaseBomb()
{
    bBombButtonDown = false;
}
void ABDPlayerController::LeftPressed()
{
    if (!CanUseGameplayInput() || bMirrorBaseClickDown) return;
    auto* Courier=Cast<ABDCharacter>(GetPawn());
    auto* Game=GetWorld()->GetAuthGameMode<ABDGameMode>();
    if (!Courier || !Game) return;
    // Temporary Mirror Lab playtest interactions. Consume both edges of the
    // click so moving an edge emitter or rotating a base never uses a bomb.
    if (!bLeftBombButtonDown) if (auto* Mirror=Cast<ABDAlphaMirrorGameMode>(Game))
    {
        FVector RayStart,RayDirection;
        if (DeprojectMousePositionToWorld(RayStart,RayDirection)
            && (Mirror->TrySwapEdgeEmitterAtRay(RayStart,RayDirection)
                || Mirror->TryRotateBaseAtRay(RayStart,RayDirection)))
        {
            bMirrorBaseClickDown=true;
            if (auto* Session=GetGameInstance<UBDAlphaSession>()) Session->MarkPractice();
            return;
        }
    }
    UpdateMouseAim(Courier);
    if (bLeftBombButtonDown) return;
    bLeftBombButtonDown=true;
    // DrawBomb first catches a nearby live bomb, retaining its fuse and charge.
    Courier->DrawBomb();
}
void ABDPlayerController::LeftReleased()
{
    if (bMirrorBaseClickDown) { bMirrorBaseClickDown=false; return; }
    if (IsPaused()) return;
    const bool bOwned=bLeftBombButtonDown;
    bLeftBombButtonDown=false;
    if (bOwned && CanUseGameplayInput()) ThrowBomb();
}
void ABDPlayerController::ThrowBomb()
{
    if (CanUseGameplayInput())
        if (auto* Courier = Cast<ABDCharacter>(GetPawn()))
        {
            // Input callbacks run before PlayerTick's usual aim update.
            UpdateMouseAim(Courier);
            Courier->ThrowBomb();
        }
}
void ABDPlayerController::TogglePause()
{
    if (auto* Session=GetGameInstance<UBDAlphaSession>()) { Session->TogglePause(); return; }
    const bool bWasPaused = IsPaused();
    SetPause(!bWasPaused);
    if (bWasPaused && bLeftBombButtonDown && !IsInputKeyDown(EKeys::LeftMouseButton)) LeftReleased();
}
void ABDPlayerController::Restart()
{
    if (auto* Session=GetGameInstance<UBDAlphaSession>())
    {
        if (Session->GetScreen()==EBDAlphaScreen::Playing || Session->GetScreen()==EBDAlphaScreen::Pause || Session->GetScreen()==EBDAlphaScreen::Results) Session->Replay();
        return;
    }
    if (auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>()) Mode->RestartTutorial();
}
bool ABDPlayerController::CanUseGameplayInput() const
{
    if (const auto* Session=GetGameInstance<UBDAlphaSession>())
        if (Session->GetScreen()!=EBDAlphaScreen::Playing && Session->GetScreen()!=EBDAlphaScreen::MainMenu) return false;
    const auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>();
    return !IsPaused() && Mode && Mode->IsGameplayInputAllowed();
}
bool ABDPlayerController::CanUseExperimentInput() const
{
    if (!CanUseGameplayInput()) return false;
    const auto* Session=GetGameInstance<UBDAlphaSession>();
    return !Session || Session->GetScreen()==EBDAlphaScreen::Playing;
}
void ABDPlayerController::SelectTimedBomb()
{
    if (CanUseExperimentInput())
        if (auto* Game=GetWorld()->GetAuthGameMode<ABDGameMode>())
            Game->SetSelectedBombType(Cast<ABDCharacter>(GetPawn()),EBDBombType::Timed);
}
void ABDPlayerController::SelectImpactBomb()
{
    if (CanUseExperimentInput())
        if (auto* Game=GetWorld()->GetAuthGameMode<ABDGameMode>())
            Game->SetSelectedBombType(Cast<ABDCharacter>(GetPawn()),EBDBombType::Impact);
}
void ABDPlayerController::SelectRemoteBomb()
{
    if (CanUseExperimentInput())
        if (auto* Game=GetWorld()->GetAuthGameMode<ABDGameMode>())
            Game->SetSelectedBombType(Cast<ABDCharacter>(GetPawn()),EBDBombType::Remote);
}
void ABDPlayerController::AdjustBombSize(float Steps)
{
    if (!CanUseExperimentInput()) return;
    // Keep the room interactive while tuning is open. The sidebar owns its own
    // wheel input, including its header/footer and a scroll box at either limit.
    if (const auto* Session=GetGameInstance<UBDAlphaSession>())
        if (Session->IsTuningVisible())
        {
            int32 Width=0, Height=0;
            float MouseX=0.f, MouseY=0.f;
            GetViewportSize(Width,Height);
            if (!GetMousePosition(MouseX,MouseY) || Width<=0 || Height<=0
                || MouseX<0.f || MouseY<0.f || MouseY>=Height
                || MouseX>=Width*UBDAlphaViewportClient::PlayfieldFraction(GetWorld(),Width,Height)) return;
        }
    if (auto* Courier=Cast<ABDCharacter>(GetPawn())) Courier->AdjustManualBombSize(Steps);
}
void ABDPlayerController::CycleCameraView()
{
    if (!CanUseExperimentInput()) return;
    auto* Courier=Cast<ABDCharacter>(GetPawn());
    if (!Courier) return;
    const int32 NextView=(CameraViewIndex+1)%3;
    CameraFeedback->ResetPresentation();
    if (NextView==0) { RestoreOverheadCamera(); return; }
    CameraViewIndex=NextView;
    if (!ExperimentalCamera) ExperimentalCamera=GetWorld()->SpawnActor<ACameraActor>();
    if (!ExperimentalCamera) { RestoreOverheadCamera(); return; }
    auto* Camera=ExperimentalCamera->GetCameraComponent();
    Camera->SetProjectionMode(ECameraProjectionMode::Perspective);
    Camera->SetConstraintAspectRatio(false);
    Camera->bOverrideAspectRatioAxisConstraint=true;
    Camera->SetAspectRatioAxisConstraint(AspectRatio_MaintainXFOV);
    Camera->SetFieldOfView(CameraViewIndex==1 ? 75.f : 90.f);
    UpdateExperimentalCamera(Courier);
    SetViewTarget(ExperimentalCamera);
    RefreshAlphaInput();
}
void ABDPlayerController::RestoreOverheadCamera()
{
    CameraFeedback->ResetPresentation();
    const bool bWasExperimental=CameraViewIndex!=0;
    CameraViewIndex=0;
    if (FirstPersonHiddenPawn.IsValid()) HiddenActors.Remove(FirstPersonHiddenPawn.Get());
    FirstPersonHiddenPawn.Reset();
    if (RoomCamera) SetViewTarget(RoomCamera);
    if (bWasExperimental) RefreshAlphaInput();
}
void ABDPlayerController::UpdateExperimentalCamera(ABDCharacter* Courier)
{
    if (!ExperimentalCamera || !Courier || CameraViewIndex==0) return;
    if (FirstPersonHiddenPawn.Get()!=Courier || CameraViewIndex!=2)
    {
        if (FirstPersonHiddenPawn.IsValid()) HiddenActors.Remove(FirstPersonHiddenPawn.Get());
        FirstPersonHiddenPawn.Reset();
    }
    const float Size=Courier->GetActorScale3D().GetAbsMax();
    const FVector Forward=Courier->GetActorForwardVector();
    if (CameraViewIndex==1)
    {
        const FVector Target=Courier->GetActorLocation()+FVector(0,0,35.f*Size);
        const FVector Position=Courier->GetActorLocation()-Forward*(260.f*Size)+FVector(0,0,180.f*Size);
        ExperimentalCamera->SetActorLocationAndRotation(Position,(Target-Position).Rotation());
    }
    else
    {
        // The head is hidden only for this local view. The held bomb is a
        // separate actor, so its growth and fuse remain visible at eye level.
        HiddenActors.AddUnique(Courier);
        FirstPersonHiddenPawn=Courier;
        ExperimentalCamera->SetActorLocationAndRotation(
            Courier->GetActorLocation()+Forward*(43.f*Size)+FVector(0,0,43.f*Size),
            FRotator(-5.f,Courier->GetActorRotation().Yaw,0.f));
    }
}
void ABDPlayerController::ResetBombInput()
{
    bMirrorBaseClickDown = false;
    bBombButtonDown = false;
    bLeftBombButtonDown = false;
    FlushPressedKeys();
}
void ABDPlayerController::ToggleHUD()
{
    if (auto* Session=GetGameInstance<UBDAlphaSession>()) Session->ToggleHUD();
}
void ABDPlayerController::GamepadBack()
{
    if (auto* Session=GetGameInstance<UBDAlphaSession>())
        if (Session->GetScreen()!=EBDAlphaScreen::Playing || Session->IsTuningVisible()) Session->Back();
}
void ABDPlayerController::SetPlaygroundView(const FVector& Center, float Width, float Height)
{
    OverheadPitch=-57.5f;
    SetTutorialView(Center);
    MinimumViewWidth=Width;
    MinimumViewHeight=Height;
    UpdateCameraFraming();
}
void ABDPlayerController::FollowTutorialView(const FVector& Center)
{
    if (!RoomCamera) return;
    ViewCenter = Center;
    // Feedback uses an additive lens offset and never modifies this actor's
    // transform. Moving its base leaves shake, zoom and faded walls intact.
    RoomCamera->SetActorLocation(Center-RoomCamera->GetActorForwardVector()*CameraDistance);
}
void ABDPlayerController::FollowPlaygroundView(const FVector& Center, float Width, float Height)
{
    FollowTutorialView(Center);
    MinimumViewWidth=Width;
    MinimumViewHeight=Height;
    UpdateCameraFraming();
}
void ABDPlayerController::SetTutorialView(const FVector& Center)
{
    RestoreOverheadCamera();
    if (!RoomCamera) RoomCamera = GetWorld()->SpawnActor<ACameraActor>();
    if (!RoomCamera) return;
    ViewCenter = Center;
    MinimumViewWidth = 2800.f;
    MinimumViewHeight = 1650.f;
    const FRotator Rotation(OverheadPitch, -90.f, 0.f);
    RoomCamera->SetActorLocationAndRotation(Center - Rotation.Vector()*CameraDistance, Rotation);
    auto* Camera = RoomCamera->GetCameraComponent();
    Camera->SetProjectionMode(ECameraProjectionMode::Orthographic);
    Camera->SetConstraintAspectRatio(false);
    Camera->bOverrideAspectRatioAxisConstraint = true;
    Camera->SetAspectRatioAxisConstraint(AspectRatio_MaintainXFOV);
    Camera->SetAutoCalculateOrthoPlanes(false);
    Camera->SetUpdateOrthoPlanes(false);
    Camera->SetOrthoNearClipPlane(1.f);
    Camera->SetOrthoFarClipPlane(6000.f);
    UpdateCameraFraming();
    SetViewTarget(RoomCamera);
}
float ABDPlayerController::GetViewWidth() const
{
    return RoomCamera ? RoomCamera->GetCameraComponent()->OrthoWidth : 3000.f;
}

void ABDPlayerController::ToggleTuning() { if (auto* S=GetGameInstance<UBDAlphaSession>()) S->ToggleTuning(); }
void ABDPlayerController::DebugComplete()
{
    auto* S=GetGameInstance<UBDAlphaSession>();
    auto* G=GetWorld()->GetAuthGameMode<ABDGameMode>();
    if (!S || !G || S->IsTutorial() || S->GetScreen()!=EBDAlphaScreen::Playing || G->bCompleted) return;
    S->MarkPractice();
    if (auto* Airport=Cast<ABDAlphaAirportGameMode>(G)) { Airport->DebugCompleteDelivery(); return; }
    if (!G->Crate || !G->Goal || G->Crate->IsRecovering()) return;
    G->Crate->Mesh->SetSimulatePhysics(true);
    G->Crate->Mesh->SetPhysicsLinearVelocity(FVector::ZeroVector);
    G->Crate->Mesh->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
    const float Half=G->Crate->Mesh->Bounds.BoxExtent.Z;
    G->Crate->SetActorLocationAndRotation(G->Goal->GetActorLocation()+FVector(0,0,Half+3),FRotator::ZeroRotator,false,nullptr,ETeleportType::TeleportPhysics);
}
void ABDPlayerController::AirportSmoke()
{
    if (CanUseGameplayInput()) if (auto* G=GetWorld()->GetAuthGameMode<ABDAlphaAirportGameMode>()) G->DeploySmokeTowardAim();
}
void ABDPlayerController::AirportEngine()
{
    if (CanUseGameplayInput()) if (auto* G=GetWorld()->GetAuthGameMode<ABDAlphaAirportGameMode>()) G->PressEngineControl();
}
void ABDPlayerController::ToggleAirportDemo()
{
    if (auto* Airport=GetWorld()->GetAuthGameMode<ABDAlphaAirportGameMode>()) Airport->ToggleAirportDemo();
}
