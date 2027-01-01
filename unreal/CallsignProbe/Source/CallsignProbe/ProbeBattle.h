#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "callsign_bridge.h"
#include "ProbeBattle.generated.h"

class ACameraActor;
class UInstancedStaticMeshComponent;
class UMaterialInterface;
class UStaticMesh;

// Показывает бой ядра простыми фигурами и записывает каждый кадр и каждый шаг.
// Три камеры по очереди: весь бой сверху, вид командира, вид из-за плеча бойца.
//
// Ключи командной строки:
//   -CallsignLib=   библиотека ядра        -CallsignData=  папка data/      -Out=  начало имён файлов с результатом
//   -Side=100       бойцов на сторону      -Threads=0      потоков ядра, 0: сколько есть
//   -Battle=battle  battle обычный бой, heavy без потерь и со стрельбой по расписанию, volley без потерь и с залпом по всем раз в две секунды,
//                   still бой не считается, только графика
//   -Scene=map      map: карта и бойцы на экране, empty: голый Unreal, только солнце и небо, бой при этом может считаться
//   -Quality=full   full: Lumen и виртуальные тени, как у нового проекта Unreal. light: без них
//   -Shadows=virtual  plain: в качестве full обычные тени вместо виртуальных
//   -Fps=0          предел кадров, 0 без предела
//   -Measure=20 -Settle=5   секунд замера и ожидания перед ним на каждую камеру
//   -Hold           после замера не закрываться
UCLASS()
class AProbeBattle : public AActor
{
	GENERATED_BODY()

public:
	AProbeBattle();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	struct FFrameRow
	{
		double Time = 0.0;  // секунд от пуска боя
		double FrameMs = 0.0;
		float GameMs = 0.0f, RenderMs = 0.0f, RhiMs = 0.0f, GpuMs = 0.0f;
		double CpuSeconds = 0.0;
		int32 Camera = 0, ShadersLeft = 0;
		bool bMeasured = false, bFocus = false;
	};

	bool IsSceneEmpty() const { return Scene == TEXT("empty"); }
	void ReadOptions();
	bool OpenBattle();
	void SetQuality();
	void AddLight();
	void AddGround();
	void AddObstacles();
	void AddFighters();
	UInstancedStaticMeshComponent* AddShapes(UStaticMesh* Mesh, const FLinearColor& Color, int32 Count);
	UMaterialInterface* Paint(const FLinearColor& Color);
	void ShowBattle();
	void MoveCamera();
	void RecordFrame(double Now);
	void Finish();
	void TakePictures();
	void Fail(const FString& Why);

	UPROPERTY() TObjectPtr<UStaticMesh> Cube;
	UPROPERTY() TObjectPtr<UStaticMesh> Cylinder;
	UPROPERTY() TObjectPtr<UStaticMesh> Sphere;
	UPROPERTY() TObjectPtr<UMaterialInterface> BaseMaterial;
	UPROPERTY() TObjectPtr<ACameraActor> Camera;
	UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> Bodies[3];  // свои, чужие, выбывшие
	UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> Heads;
	UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> Rifles;
	UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> Tracers;

	FString LibPath, DataDir, OutPath, BattleKind = TEXT("battle"), Quality = TEXT("full"), Scene = TEXT("map"), Shadows = TEXT("virtual");
	int32 Side = 100, Threads = 0;
	float FpsLimit = 0.0f, MeasureSeconds = 20.0f, SettleSeconds = 5.0f;
	bool bHold = false;

	const callsign_bridge* Bridge = nullptr;
	callsign_battle* Battle = nullptr;
	callsign_info Info{};
	int32 WatchedFighter = 0;
	FVector WatchedPlace = FVector::ZeroVector;

	double QuietSince = 0.0;    // с какого времени шейдеры не собираются
	double BattleBegan = -1.0;  // -1: ещё ждём
	double PreviousFrame = 0.0;
	int32 CurrentCamera = 0;
	double AskedFocusAt = 0.0;
	int32 PictureFrames = 0;
	bool bDone = false;    // замер записан, дальше только снимки экрана
	bool bFailed = false;
	TArray<FFrameRow> Frames;
	TArray<FTransform> Scratch[3], HeadPlaces, RiflePlaces, TracerPlaces;
};
