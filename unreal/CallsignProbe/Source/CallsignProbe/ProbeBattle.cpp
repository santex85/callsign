#include "ProbeBattle.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DynamicRHI.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MeshDescription.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "RHIStats.h"
#include "RenderTimer.h"
#include "ShaderCompiler.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#include "UObject/ConstructorHelpers.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogProbe, Log, All);

namespace
{
	constexpr int32 CameraCount = 3;
	const TCHAR* const CameraNames[CameraCount] = {TEXT("top"), TEXT("command"), TEXT("shoulder")};
	constexpr int32 MaxTracers = 1024;
	constexpr double QuietBeforeBattle = 5.0;
	constexpr float CameraFov = 60.0f;

	// Ядро: метры, правая система. Unreal: сантиметры, левая. Ось Y отражаем.
	FVector ToUnreal(const float (&P)[3]) { return FVector(P[0], -P[1], P[2]) * 100.0; }

	// Фигуры движка размером 100 см, середина в центре.
	FTransform Shape(const FQuat& Turn, const FVector& Center, const FVector& SizeCm) { return FTransform(Turn, Center, SizeCm / 100.0); }

	// Спрятать фигуру: нулевой размер на том же месте, чтобы границы всего набора не разъезжались.
	FTransform Hidden(const FVector& Place) { return FTransform(FQuat::Identity, Place, FVector::ZeroVector); }

	void SetVariable(const TCHAR* Name, int32 Value)
	{
		if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			Variable->Set(Value, ECVF_SetByConsole);
		}
		else
		{
			UE_LOG(LogProbe, Warning, TEXT("нет настройки %s"), Name);
		}
	}
}

AProbeBattle::AProbeBattle()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeMesh(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderMesh(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereMesh(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Material(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	Cube = CubeMesh.Object;
	Cylinder = CylinderMesh.Object;
	Sphere = SphereMesh.Object;
	BaseMaterial = Material.Object;
}

void AProbeBattle::BeginPlay()
{
	Super::BeginPlay();
	ReadOptions();
	if (!OpenBattle()) return;
	SetQuality();
	AddLight();
	if (!IsSceneEmpty())
	{
		AddGround();
		AddObstacles();
		AddFighters();
	}
	Camera = GetWorld()->SpawnActor<ACameraActor>();
	Camera->GetCameraComponent()->SetFieldOfView(CameraFov);
	Camera->GetCameraComponent()->SetConstraintAspectRatio(false);
	if (bWatch) WatchBegin();
	else Frames.Reserve(200000);
	ShowBattle();
	MoveCamera();
	QuietSince = PreviousFrame = FPlatformTime::Seconds();
}

void AProbeBattle::EndPlay(const EEndPlayReason::Type Reason)
{
	if (Battle) Bridge->close(Battle);
	Battle = nullptr;
	Super::EndPlay(Reason);
}

void AProbeBattle::Fail(const FString& Why)
{
	UE_LOG(LogProbe, Error, TEXT("%s"), *Why);
	if (!OutPath.IsEmpty()) FFileHelper::SaveStringToFile(Why, *(OutPath + TEXT("-error.txt")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	bFailed = true;
	FPlatformMisc::RequestExit(false);
}

void AProbeBattle::ReadOptions()
{
	const TCHAR* Line = FCommandLine::Get();
	FParse::Value(Line, TEXT("CallsignLib="), LibPath);
	FParse::Value(Line, TEXT("CallsignData="), DataDir);
	FParse::Value(Line, TEXT("Out="), OutPath);
	FParse::Value(Line, TEXT("Battle="), BattleKind);
	FParse::Value(Line, TEXT("Quality="), Quality);
	FParse::Value(Line, TEXT("Scene="), Scene);
	FParse::Value(Line, TEXT("Shadows="), Shadows);
	FParse::Value(Line, TEXT("Side="), Side);
	FParse::Value(Line, TEXT("Threads="), Threads);
	FParse::Value(Line, TEXT("Fps="), FpsLimit);
	FParse::Value(Line, TEXT("Measure="), MeasureSeconds);
	FParse::Value(Line, TEXT("Settle="), SettleSeconds);
	bHold = FParse::Param(Line, TEXT("Hold"));
	bWatch = FParse::Param(Line, TEXT("Watch"));
}

bool AProbeBattle::OpenBattle()
{
	const bool bKnown = BattleKind == TEXT("battle") || BattleKind == TEXT("heavy") || BattleKind == TEXT("volley") || BattleKind == TEXT("still");
	if (!bKnown || (Quality != TEXT("full") && Quality != TEXT("light")) || (Scene != TEXT("map") && !IsSceneEmpty()) ||
		(Shadows != TEXT("virtual") && Shadows != TEXT("plain")) || Side < 1 || Threads < 0)
	{
		Fail(TEXT("плохое значение -Battle, -Scene, -Shadows, -Quality, -Side или -Threads"));
		return false;
	}
	void* Library = FPlatformProcess::GetDllHandle(*LibPath);
	if (!Library)
	{
		Fail(TEXT("не открылась библиотека ядра: ") + LibPath);
		return false;
	}
	using FGetBridge = const callsign_bridge* (*)();
	const FGetBridge GetBridge = reinterpret_cast<FGetBridge>(FPlatformProcess::GetDllExport(Library, TEXT("callsign_get_bridge")));
	Bridge = GetBridge ? GetBridge() : nullptr;
	if (!Bridge || Bridge->version != CALLSIGN_BRIDGE_VERSION)
	{
		Fail(TEXT("библиотека ядра другой версии"));
		return false;
	}
	const FTCHARToUTF8 Data(*DataDir);
	callsign_wish Wish{};
	Wish.data_dir = Data.Get();
	Wish.per_side = static_cast<uint32>(Side);
	Wish.threads = static_cast<uint32>(Threads);
	Wish.kind = BattleKind == TEXT("heavy") ? 1 : BattleKind == TEXT("volley") ? 2 : 0;
	Wish.seconds = bWatch ? 1800.0 : CameraCount * (SettleSeconds + MeasureSeconds) + 1.0;
	Battle = Bridge->open(&Wish);
	if (!Battle)
	{
		Fail(FString(TEXT("бой не открылся: ")) + UTF8_TO_TCHAR(Bridge->last_error()));
		return false;
	}
	Bridge->info(Battle, &Info);
	return true;
}

void AProbeBattle::SetQuality()
{
	const bool bFull = Quality == TEXT("full");
	SetVariable(TEXT("r.DynamicGlobalIlluminationMethod"), bFull ? 1 : 0);
	SetVariable(TEXT("r.ReflectionMethod"), bFull ? 1 : 0);
	SetVariable(TEXT("r.Shadow.Virtual.Enable"), bFull && Shadows == TEXT("virtual") ? 1 : 0);
	SetVariable(TEXT("r.AntiAliasingMethod"), bFull ? 4 : 2);
	SetVariable(TEXT("r.ScreenPercentage"), 100);
	SetVariable(TEXT("r.VSync"), 0);
	SetVariable(TEXT("rhi.SyncInterval"), 0);
	// Сглаживание движка само держит кадры в своих пределах, даже когда t.MaxFPS равен нулю.
	GEngine->bSmoothFrameRate = false;
	GEngine->bUseFixedFrameRate = false;
	GEngine->SetMaxFPS(FpsLimit);
}

UMaterialInterface* AProbeBattle::Paint(const FLinearColor& Color)
{
	UMaterialInstanceDynamic* Painted = UMaterialInstanceDynamic::Create(BaseMaterial, this);
	Painted->SetVectorParameterValue(TEXT("Color"), Color);
	return Painted;
}

void AProbeBattle::AddLight()
{
	UDirectionalLightComponent* Sun = NewObject<UDirectionalLightComponent>(this);
	Sun->SetMobility(EComponentMobility::Movable);
	Sun->SetupAttachment(RootComponent);
	Sun->SetWorldRotation(FRotator(-40.0, -60.0, 0.0));
	Sun->SetAtmosphereSunLight(true);
	Sun->RegisterComponent();

	USkyAtmosphereComponent* Sky = NewObject<USkyAtmosphereComponent>(this);
	Sky->SetupAttachment(RootComponent);
	Sky->RegisterComponent();

	USkyLightComponent* SkyLight = NewObject<USkyLightComponent>(this);
	SkyLight->SetMobility(EComponentMobility::Movable);
	SkyLight->SetupAttachment(RootComponent);
	SkyLight->SetRealTimeCapture(true);
	SkyLight->RegisterComponent();
}

// Каждый участок земли 25×25 м отдельным компонентом, как будет у настоящего плагина земли. У одинаковых участков общая сетка:
// видеокарта рисует столько же, памяти уходит меньше.
void AProbeBattle::AddGround()
{
	constexpr uint32 Steps[] = {1, 2, 4, 10};  // клеток на вершину в каждом уровне подробности
	constexpr float Sizes[] = {1.0f, 0.35f, 0.15f, 0.06f};
	UMaterialInterface* Soil = Paint(FLinearColor(0.16f, 0.12f, 0.06f));
	TMap<uint64, UStaticMesh*> Known;
	for (uint32 Y = 0; Y < Info.tiles_y; ++Y)
	{
		for (uint32 X = 0; X < Info.tiles_x; ++X)
		{
			callsign_ground Ground{};
			if (!Bridge->ground(Battle, X, Y, Steps[0], &Ground))
			{
				Fail(TEXT("не построилась земля"));
				return;
			}
			const FVector Origin = ToUnreal(Ground.origin);
			UStaticMesh*& Mesh = Known.FindOrAdd(Ground.same_shape);
			if (!Mesh)
			{
				FMeshDescription Levels[UE_ARRAY_COUNT(Steps)];
				TArray<const FMeshDescription*> Pointers;
				for (int32 Level = 0; Level < UE_ARRAY_COUNT(Steps); ++Level)
				{
					if (!Bridge->ground(Battle, X, Y, Steps[Level], &Ground)) continue;
					FMeshDescription& Out = Levels[Level];
					FStaticMeshAttributes Attributes(Out);
					Attributes.Register();
					Out.ReserveNewVertices(Ground.vertices);
					Out.ReserveNewVertexInstances(Ground.vertices);
					Out.ReserveNewTriangles(Ground.indices / 3);
					const FPolygonGroupID Group = Out.CreatePolygonGroup();
					Attributes.GetPolygonGroupMaterialSlotNames()[Group] = TEXT("Soil");
					TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
					TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
					TVertexInstanceAttributesRef<FVector3f> Tangents = Attributes.GetVertexInstanceTangents();
					TVertexInstanceAttributesRef<float> Signs = Attributes.GetVertexInstanceBinormalSigns();
					TArray<FVertexInstanceID> Corners;
					Corners.Reserve(Ground.vertices);
					for (uint32 V = 0; V < Ground.vertices; ++V)
					{
						const float* P = Ground.positions + V * 3;
						const float* N = Ground.normals + V * 3;
						const FVertexID Vertex = Out.CreateVertex();
						Positions[Vertex] = FVector3f(P[0], -P[1], P[2]) * 100.0f;
						const FVertexInstanceID Corner = Out.CreateVertexInstance(Vertex);
						Normals[Corner] = FVector3f(N[0], -N[1], N[2]);
						Tangents[Corner] = FVector3f(1.0f, 0.0f, 0.0f);
						Signs[Corner] = 1.0f;
						Corners.Add(Corner);
					}
					// Порядок вершин прежний: отражение Y само превращает обход в тот, который Unreal считает лицевым.
					for (uint32 I = 0; I < Ground.indices; I += 3)
					{
						const FVertexInstanceID Triangle[3] = {Corners[Ground.triangles[I]], Corners[Ground.triangles[I + 1]], Corners[Ground.triangles[I + 2]]};
						Out.CreateTriangle(Group, Triangle);
					}
					Pointers.Add(&Out);
				}
				Mesh = NewObject<UStaticMesh>(this);
				Mesh->GetStaticMaterials().Add(FStaticMaterial(Soil, TEXT("Soil")));
				UStaticMesh::FBuildMeshDescriptionsParams Params;
				Params.bMarkPackageDirty = false;
				Params.bCommitMeshDescription = false;
				Params.bFastBuild = true;
				Mesh->BuildFromMeshDescriptions(Pointers, Params);
				for (int32 Level = 0; Level < Pointers.Num(); ++Level) Mesh->GetRenderData()->ScreenSize[Level].Default = Sizes[Level];
			}
			UStaticMeshComponent* Tile = NewObject<UStaticMeshComponent>(this);
			Tile->SetMobility(EComponentMobility::Movable);
			Tile->SetupAttachment(RootComponent);
			Tile->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Tile->SetCanEverAffectNavigation(false);
			Tile->SetStaticMesh(Mesh);
			Tile->SetWorldLocation(Origin);
			Tile->RegisterComponent();
		}
	}
	UE_LOG(LogProbe, Display, TEXT("земля: участков %u, разных %d"), Info.tiles_x * Info.tiles_y, Known.Num());
}

UInstancedStaticMeshComponent* AProbeBattle::AddShapes(UStaticMesh* Mesh, const FLinearColor& Color, int32 Count)
{
	UInstancedStaticMeshComponent* Shapes = NewObject<UInstancedStaticMeshComponent>(this);
	Shapes->SetMobility(EComponentMobility::Movable);
	Shapes->SetupAttachment(RootComponent);
	Shapes->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Shapes->SetCanEverAffectNavigation(false);
	Shapes->SetStaticMesh(Mesh);
	Shapes->SetMaterial(0, Paint(Color));
	Shapes->RegisterComponent();
	TArray<FTransform> Places;
	Places.Init(Hidden(FVector::ZeroVector), Count);
	if (Count > 0) Shapes->AddInstances(Places, false, true, false);
	return Shapes;
}

void AProbeBattle::AddObstacles()
{
	const FLinearColor Colors[] = {
		FLinearColor(0.20f, 0.15f, 0.08f), FLinearColor(0.12f, 0.07f, 0.03f), FLinearColor(0.35f, 0.10f, 0.06f),
		FLinearColor(0.40f, 0.40f, 0.38f), FLinearColor(0.20f, 0.22f, 0.25f), FLinearColor(0.06f, 0.16f, 0.03f)};
	TArray<FTransform> Places[UE_ARRAY_COUNT(Colors)];
	for (uint32 I = 0; I < Info.obstacles; ++I)
	{
		callsign_obstacle O{};
		Bridge->obstacle(Battle, I, &O);
		if (O.material >= UE_ARRAY_COUNT(Colors)) continue;
		const FVector A = ToUnreal(O.min);
		const FVector B = ToUnreal(O.max);
		Places[O.material].Add(Shape(FQuat::Identity, (A + B) / 2.0, (B - A).GetAbs()));
	}
	for (int32 M = 0; M < UE_ARRAY_COUNT(Colors); ++M)
	{
		if (Places[M].Num() > 0) AddShapes(Cube, Colors[M], 0)->AddInstances(Places[M], false, true, false);
	}
}

void AProbeBattle::AddFighters()
{
	const int32 All = static_cast<int32>(Info.fighters);
	Bodies[0] = AddShapes(Cylinder, FLinearColor(0.05f, 0.20f, 0.45f), All);
	Bodies[1] = AddShapes(Cylinder, FLinearColor(0.50f, 0.08f, 0.04f), All);
	Bodies[2] = AddShapes(Cylinder, FLinearColor(0.02f, 0.02f, 0.02f), All);
	Heads = AddShapes(Sphere, FLinearColor(0.55f, 0.38f, 0.26f), All);
	Rifles = AddShapes(Cube, FLinearColor(0.03f, 0.03f, 0.03f), All);
	Tracers = AddShapes(Cube, FLinearColor(1.0f, 0.75f, 0.2f), MaxTracers);
	Tracers->SetCastShadow(false);

	// За кем следит третья камера: свой, ближайший к середине передней линии.
	callsign_view View{};
	Bridge->look(Battle, &View);
	double Best = TNumericLimits<double>::Max();
	for (uint32 I = 0; I < View.fighters; ++I)
	{
		const callsign_fighter& F = View.now[I];
		const double Distance = FVector2D(F.position[0] - Info.width_m / 2, F.position[1] - Info.depth_m / 2).Size();
		if (F.side == 0 && Distance < Best)
		{
			Best = Distance;
			WatchedFighter = static_cast<int32>(I);
		}
	}
}

// Между двумя последними шагами место и поворот идут плавно, показ отстаёт от боя на один шаг.
void AProbeBattle::ShowBattle()
{
	if (IsSceneEmpty()) return;
	callsign_view View{};
	Bridge->look(Battle, &View);
	const float Alpha = BattleBegan < 0.0 ? 1.0f : FMath::Clamp(static_cast<float>(View.age_s / 0.05), 0.0f, 1.0f);
	const int32 Count = static_cast<int32>(View.fighters);
	for (TArray<FTransform>& Places : Scratch) Places.SetNum(Count);
	HeadPlaces.SetNum(Count);
	RiflePlaces.SetNum(Count);
	for (int32 I = 0; I < Count; ++I)
	{
		const callsign_fighter& From = View.before[I];
		const callsign_fighter& To = View.now[I];
		const FVector Place = FMath::Lerp(ToUnreal(From.position), ToUnreal(To.position), Alpha);
		const FQuat Turn = FQuat::Slerp(FQuat(FVector::UpVector, -From.facing_rad), FQuat(FVector::UpVector, -To.facing_rad), Alpha);
		const double Length = FMath::Lerp(From.half_length_m, To.half_length_m, Alpha) * 200.0;
		const double Width = FMath::Lerp(From.half_width_m, To.half_width_m, Alpha) * 200.0;
		const double Top = FMath::Lerp(From.top_m, To.top_m, Alpha) * 100.0;
		const double Muzzle = FMath::Lerp(From.muzzle_m, To.muzzle_m, Alpha) * 100.0;
		const double Head = 24.0;
		const double Torso = FMath::Max(Top - Head, Top * 0.7);
		const int32 Kind = To.active ? static_cast<int32>(To.side) : 2;
		for (TArray<FTransform>& Places : Scratch) Places[I] = Hidden(Place);
		Scratch[Kind][I] = Shape(Turn, Place + FVector(0.0, 0.0, Torso / 2.0), FVector(Length, Width, Torso));
		// У лежащего голова впереди, у стоящего сверху.
		const double Forward = Length > 100.0 ? Length / 2.0 : 0.0;
		HeadPlaces[I] = Shape(Turn, Place + Turn.RotateVector(FVector(Forward, 0.0, Top - Head / 2.0)), FVector(Head));
		RiflePlaces[I] = Shape(Turn, Place + Turn.RotateVector(FVector(Length / 2.0 + 25.0, 10.0, Muzzle)), FVector(90.0, 5.0, 8.0));
		if (I == WatchedFighter) WatchedPlace = Place;
	}
	// Без bMarkRenderStateDirty: с ним движок каждый кадр создавал бы набор заново, без него шлёт только перемены.
	for (int32 K = 0; K < 3; ++K) Bodies[K]->BatchUpdateInstancesTransforms(0, Scratch[K], true, false, false);
	Heads->BatchUpdateInstancesTransforms(0, HeadPlaces, true, false, false);
	Rifles->BatchUpdateInstancesTransforms(0, RiflePlaces, true, false, false);

	TracerPlaces.Init(Hidden(FVector(Info.width_m, -Info.depth_m, 0.0) * 50.0), MaxTracers);
	for (int32 I = 0; I < FMath::Min<int32>(View.bullets, MaxTracers); ++I)
	{
		const callsign_bullet& B = View.flying[I];
		const FVector Velocity = ToUnreal(B.velocity);
		TracerPlaces[I] = Shape(Velocity.ToOrientationQuat(), ToUnreal(B.position) + Velocity * (Alpha * 0.05), FVector(300.0, 4.0, 4.0));
	}
	Tracers->BatchUpdateInstancesTransforms(0, TracerPlaces, true, false, true);
}

void AProbeBattle::MoveCamera()
{
	const double Width = Info.width_m * 100.0;
	const double Depth = Info.depth_m * 100.0;
	const FVector Middle(Width / 2.0, -Depth / 2.0, 0.0);
	FVector Place;
	FRotator Look;  // -90 по Yaw: в сторону чужих, на север
	if (CurrentCamera == 0)
	{
		// Угол камеры движок понимает как ширину при 16:9 и при другом экране сохраняет высоту картинки.
		const double HalfUp = FMath::Tan(FMath::DegreesToRadians(CameraFov / 2.0)) * 9.0 / 16.0;
		FVector2D Screen(16.0, 9.0);
		if (GEngine->GameViewport) GEngine->GameViewport->GetViewportSize(Screen);
		const double Aspect = Screen.X > 0.0 && Screen.Y > 0.0 ? Screen.X / Screen.Y : 16.0 / 9.0;
		const double Height = FMath::Max(Depth, Width / Aspect) * 1.05 / (2.0 * HalfUp);
		Place = Middle + FVector(0.0, 0.0, Height);
		Look = FRotator(-90.0, -90.0, 0.0);
	}
	else if (CurrentCamera == 1)
	{
		Place = Middle + FVector(0.0, 5000.0, 4500.0);
		Look = FRotator(-40.0, -90.0, 0.0);
	}
	else
	{
		Place = WatchedPlace + FVector(60.0, 400.0, 230.0);
		Look = FRotator(-15.0, -90.0, 0.0);
	}
	Camera->SetActorLocationAndRotation(Place, Look);
	if (APlayerController* Player = GetWorld()->GetFirstPlayerController())
	{
		if (Player->GetViewTarget() != Camera) Player->SetViewTarget(Camera);
	}
}

void AProbeBattle::RecordFrame(double Now)
{
	FFrameRow& F = Frames.AddDefaulted_GetRef();
	F.Time = BattleBegan < 0.0 ? -1.0 : Now - BattleBegan;
	F.FrameMs = (Now - PreviousFrame) * 1000.0;
	// Эти величины движок заполняет сам, они относятся к предыдущему кадру, те же показывает stat unit.
	F.GameMs = FPlatformTime::ToMilliseconds(GGameThreadTime);
	F.RenderMs = FPlatformTime::ToMilliseconds(GRenderThreadTime);
	F.RhiMs = FPlatformTime::ToMilliseconds(GRHIThreadTime);
	F.GpuMs = FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0));
	F.CpuSeconds = Bridge->process_cpu_s();
	F.ShadersLeft = GShaderCompilingManager ? GShaderCompilingManager->GetNumRemainingJobs() : 0;
	F.bFocus = FApp::HasFocus();
	F.Camera = CurrentCamera;
	if (BattleBegan >= 0.0) F.bMeasured = F.Time - CurrentCamera * (SettleSeconds + MeasureSeconds) >= SettleSeconds;
}

void AProbeBattle::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!Battle || bFailed) return;
	const double Now = FPlatformTime::Seconds();
	if (bWatch)
	{
		WatchFrame(Now);
		return;
	}
	if (!bDone) RecordFrame(Now);
	PreviousFrame = Now;

	if (BattleBegan < 0.0)
	{
		if (Frames.Last().ShadersLeft > 0) QuietSince = Now;
		// Программу, запущенную из терминала, система вперёд не выводит, а окно без фокуса может притормозить.
		if (!FApp::HasFocus() && Now - AskedFocusAt > 1.0)
		{
			AskedFocusAt = Now;
			FPlatformApplicationMisc::ActivateApplication();
		}
		if (Now - QuietSince >= QuietBeforeBattle)
		{
			BattleBegan = Now;
			if (BattleKind != TEXT("still")) Bridge->start(Battle);
		}
	}
	else if (!bDone)
	{
		const double Passed = Now - BattleBegan;
		const double OneCamera = SettleSeconds + MeasureSeconds;
		if (Passed >= OneCamera * CameraCount)
		{
			Finish();
		}
		CurrentCamera = FMath::Min(static_cast<int32>(Passed / OneCamera), CameraCount - 1);
	}
	else
	{
		TakePictures();
	}
	ShowBattle();
	MoveCamera();
}

void AProbeBattle::Finish()
{
	bDone = true;
	TArray<FString> Lines;
	Lines.Add(TEXT("time_s,camera,measured,frame_ms,game_ms,render_ms,rhi_ms,gpu_ms,cpu_s,shaders_left,focus"));
	for (const FFrameRow& F : Frames)
	{
		Lines.Add(FString::Printf(TEXT("%.5f,%s,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.5f,%d,%d"), F.Time, CameraNames[F.Camera], F.bMeasured ? 1 : 0, F.FrameMs,
			F.GameMs, F.RenderMs, F.RhiMs, F.GpuMs, F.CpuSeconds, F.ShadersLeft, F.bFocus ? 1 : 0));
	}
	const auto Encoding = FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM;
	bool bSaved = FFileHelper::SaveStringArrayToFile(Lines, *(OutPath + TEXT("-frames.csv")), Encoding);

	Lines.Reset();
	Lines.Add(TEXT("tick,step_ms,late_ms,ended_s,active,digest"));
	callsign_step Steps[256];
	while (const uint32 Count = Bridge->take_steps(Battle, Steps, UE_ARRAY_COUNT(Steps)))
	{
		for (uint32 I = 0; I < Count; ++I)
		{
			const callsign_step& S = Steps[I];
			Lines.Add(FString::Printf(TEXT("%lld,%.5f,%.5f,%.5f,%u,%llu"), static_cast<long long>(S.tick), S.step_ms, S.late_ms, S.ended_s, S.active,
				static_cast<unsigned long long>(S.digest)));
		}
	}
	bSaved &= FFileHelper::SaveStringArrayToFile(Lines, *(OutPath + TEXT("-steps.csv")), Encoding);

	Lines.Reset();
	FVector2D Size = FVector2D::ZeroVector;
	if (GEngine->GameViewport) GEngine->GameViewport->GetViewportSize(Size);
	Lines.Add(TEXT("engine=") + FEngineVersion::Current().ToString());
	Lines.Add(FString(TEXT("build=")) + LexToString(FApp::GetBuildConfiguration()) + (WITH_EDITOR ? TEXT(" editor -game") : TEXT(" packaged")));
	Lines.Add(TEXT("gpu=") + GRHIAdapterName);
	Lines.Add(FString::Printf(TEXT("resolution=%.0fx%.0f"), Size.X, Size.Y));
	// На Mac в окне кадры всегда привязаны к экрану, r.VSync снимает это только в настоящем полном экране (MetalViewport.cpp).
	const FViewport* Viewport = GEngine->GameViewport ? GEngine->GameViewport->Viewport : nullptr;
	Lines.Add(FString::Printf(TEXT("exclusive_fullscreen=%d"), Viewport && Viewport->IsExclusiveFullscreen() ? 1 : 0));
	Lines.Add(FString::Printf(TEXT("side=%d\nbattle=%s\nscene=%s\nquality=%s\nfps_limit=%.0f"), Side, *BattleKind, *Scene, *Quality, GEngine->GetMaxFPS()));
	Lines.Add(FString::Printf(TEXT("core_threads=%u\ncore_state=%d"), Info.threads, Bridge->finished(Battle)));
	Lines.Add(FString::Printf(TEXT("planned_s=%.3f"), CameraCount * (SettleSeconds + MeasureSeconds)));
	Lines.Add(FString::Printf(TEXT("smooth_frame_rate=%d\nfixed_frame_rate=%d"), GEngine->bSmoothFrameRate ? 1 : 0, GEngine->bUseFixedFrameRate ? 1 : 0));
	for (const TCHAR* Name : {TEXT("r.DynamicGlobalIlluminationMethod"), TEXT("r.ReflectionMethod"), TEXT("r.Shadow.Virtual.Enable"), TEXT("r.AntiAliasingMethod"), TEXT("r.GenerateMeshDistanceFields"),
			 TEXT("r.ScreenPercentage"), TEXT("r.VSync"), TEXT("rhi.SyncInterval"), TEXT("t.MaxFPS"), TEXT("sg.ShadowQuality"), TEXT("sg.GlobalIlluminationQuality")})
	{
		const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
		Lines.Add(FString::Printf(TEXT("%s=%s"), Name, Variable ? *Variable->GetString() : TEXT("нет")));
	}
	bSaved &= FFileHelper::SaveStringArrayToFile(Lines, *(OutPath + TEXT("-run.txt")), Encoding);
	if (!bSaved) UE_LOG(LogProbe, Error, TEXT("результат не записан: %s"), *OutPath);
	UE_LOG(LogProbe, Display, TEXT("замер закончен: %s"), *OutPath);
}

// Снимки экрана после замера: первый снимок останавливает картинку на секунды.
void AProbeBattle::TakePictures()
{
	constexpr int32 FramesPerCamera = 90;
	constexpr int32 ShotAt = 60;  // картинка успевает устояться
	const int32 Turn = PictureFrames / FramesPerCamera;
	if (Turn >= CameraCount)
	{
		if (!bHold) FPlatformMisc::RequestExit(false);
		return;
	}
	CurrentCamera = Turn;
	if (PictureFrames % FramesPerCamera == ShotAt)
	{
		FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("%s-%s.png"), *OutPath, CameraNames[Turn]), false, false);
	}
	++PictureFrames;
}
