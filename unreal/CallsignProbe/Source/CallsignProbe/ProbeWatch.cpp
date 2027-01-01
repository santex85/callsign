// Просмотр боя человеком (-Watch). Бой считается так же, как в замере, но ничего не записывается.
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "DynamicRHI.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "ProbeBattle.h"
#include "RHIStats.h"
#include "RenderTimer.h"
#include "ShaderCompiler.h"

namespace
{
	constexpr double StepLimitMs = 50.0;
	constexpr double StepsShownS = 5.0;    // шаги расчёта показываем за последние секунды
	constexpr double CountEveryS = 0.5;    // как часто обновляются числа
	constexpr double FlySpeedCm = 1500.0;  // 15 м/с
	constexpr double DegreesPerMouse = 2.5;

	FString Number(double Value, int32 Digits = 1) 
	{
		return (Digits == 0 ? FString::Printf(TEXT("%.0f"), Value) : FString::Printf(TEXT("%.1f"), Value)).Replace(TEXT("."), TEXT(","));
	}
}

void AProbeBattle::WatchBegin()
{
	// Обычная яркость: без поправки простые цвета выходят бледными.
	FPostProcessSettings& Picture = Camera->GetCameraComponent()->PostProcessSettings;
	Picture.bOverride_AutoExposureBias = true;
	Picture.AutoExposureBias = 0.0f;
	if (APlayerController* Player = GetWorld()->GetFirstPlayerController())
	{
		Player->SetInputMode(FInputModeGameOnly());
		Player->SetShowMouseCursor(false);
	}
	CountedSince = FPlatformTime::Seconds();
	CpuAtCount = Bridge->process_cpu_s();
}

void AProbeBattle::WatchFrame(double Now)
{
	const double FrameMs = (Now - PreviousFrame) * 1000.0;
	PreviousFrame = Now;
	if (BattleBegan < 0.0)
	{
		if (GShaderCompilingManager && GShaderCompilingManager->GetNumRemainingJobs() > 0) QuietSince = Now;
		if (!FApp::HasFocus() && Now - AskedFocusAt > 1.0)
		{
			AskedFocusAt = Now;
			FPlatformApplicationMisc::ActivateApplication();
		}
		if (Now - QuietSince >= 1.5)
		{
			BattleBegan = Now;
			if (BattleKind != TEXT("still")) Bridge->start(Battle);
		}
	}
	WatchCount(Now, FrameMs);
	WatchInput(static_cast<float>(FMath::Min(FrameMs / 1000.0, 0.1)));
	ShowBattle();
	WatchPlaceCamera();
}

void AProbeBattle::WatchCount(double Now, double FrameMs)
{
	callsign_step Steps[64];
	while (const uint32 Count = Bridge->take_steps(Battle, Steps, UE_ARRAY_COUNT(Steps)))
	{
		for (uint32 I = 0; I < Count; ++I)
		{
			if (Steps[I].tick <= 1) continue;  // первый шаг особый: все решают сразу
			WatchSteps.Add({Steps[I].ended_s, Steps[I].step_ms});
			WorstStepMs = FMath::Max(WorstStepMs, Steps[I].step_ms);
			LateSteps += Steps[I].step_ms > StepLimitMs ? 1 : 0;
		}
	}
	if (WatchSteps.Num() > 0)
	{
		const double Oldest = WatchSteps.Last().EndedS - StepsShownS;
		WatchSteps.RemoveAll([Oldest](const FWatchStep& Step) { return Step.EndedS < Oldest; });
	}

	++FramesCounted;
	LongestFrameMs = FMath::Max(LongestFrameMs, FrameMs);
	GameSum += FPlatformTime::ToMilliseconds(GGameThreadTime);
	RenderSum += FPlatformTime::ToMilliseconds(GRenderThreadTime);
	GpuSum += FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0));
	const double Passed = Now - CountedSince;
	if (Passed < CountEveryS) return;

	const double Cpu = Bridge->process_cpu_s();
	ShownFps = FramesCounted / Passed;
	ShownLongestMs = LongestFrameMs;
	ShownCores = (Cpu - CpuAtCount) / Passed;
	ShownGameMs = GameSum / FramesCounted;
	ShownRenderMs = RenderSum / FramesCounted;
	ShownGpuMs = GpuSum / FramesCounted;
	CountedSince = Now;
	CpuAtCount = Cpu;
	FramesCounted = 0;
	LongestFrameMs = GameSum = RenderSum = GpuSum = 0.0;

	callsign_view View{};
	Bridge->look(Battle, &View);
	for (int32 S = 0; S < 2; ++S) InRanks[S] = OfAll[S] = 0;
	for (uint32 I = 0; I < View.fighters; ++I)
	{
		++OfAll[View.now[I].side];
		InRanks[View.now[I].side] += View.now[I].active ? 1 : 0;
	}
}

void AProbeBattle::WatchInput(float Seconds)
{
	APlayerController* Player = GetWorld()->GetFirstPlayerController();
	if (!Player) return;
	const auto Pressed = [Player](const FKey& Key) { return Player->WasInputKeyJustPressed(Key); };
	const auto Held = [Player](const FKey& A, const FKey& B) { return Player->IsInputKeyDown(A) || Player->IsInputKeyDown(B) ? 1.0 : 0.0; };

	if (Pressed(EKeys::Escape))
	{
		FPlatformMisc::RequestExit(false);
		return;
	}
	if (Pressed(EKeys::H)) bShowKeys = !bShowKeys;
	if (Pressed(EKeys::F)) GEngine->SetMaxFPS(GEngine->GetMaxFPS() > 0.0f ? 0.0f : 60.0f);
	if (Pressed(EKeys::One)) WatchView = EWatchView::Top;
	if (Pressed(EKeys::Two)) WatchView = EWatchView::Command;
	if (Pressed(EKeys::Three))
	{
		WatchView = EWatchView::Fighter;
		WatchDistance = 400.0;
		WatchLook.Pitch = -15.0;
	}
	if (Pressed(EKeys::Tab)) WatchFighter(false);
	if (Pressed(EKeys::Four)) WatchFighter(true);
	if (Pressed(EKeys::MouseScrollUp)) WatchDistance = FMath::Max(WatchDistance * 0.85, 200.0);
	if (Pressed(EKeys::MouseScrollDown)) WatchDistance = FMath::Min(WatchDistance / 0.85, 20000.0);

	double MouseX = 0.0, MouseY = 0.0;
	Player->GetInputMouseDelta(MouseX, MouseY);
	const FVector Push(Held(EKeys::W, EKeys::Up) - Held(EKeys::S, EKeys::Down), Held(EKeys::D, EKeys::Right) - Held(EKeys::A, EKeys::Left),
		Held(EKeys::E, EKeys::PageUp) - Held(EKeys::Q, EKeys::PageDown));
	const bool bFlies = !Push.IsZero();
	const bool bTurns = MouseX != 0.0 || MouseY != 0.0;
	if (WatchView != EWatchView::Free && (bFlies || (bTurns && WatchView != EWatchView::Fighter)))
	{
		// Дальше с того же места, откуда смотрели.
		WatchView = EWatchView::Free;
		WatchPlace = Camera->GetActorLocation();
		WatchLook = Camera->GetActorRotation();
	}
	WatchLook.Yaw += MouseX * DegreesPerMouse;
	WatchLook.Pitch = FMath::Clamp(WatchLook.Pitch + MouseY * DegreesPerMouse, -89.0, WatchView == EWatchView::Fighter ? -3.0 : 89.0);
	WatchLook.Roll = 0.0;
	if (bFlies)
	{
		const double Fast = Held(EKeys::LeftShift, EKeys::RightShift) > 0.0 ? 4.0 : 1.0;
		WatchPlace += (WatchLook.RotateVector(FVector(Push.X, Push.Y, 0.0)) + FVector(0.0, 0.0, Push.Z)) * (FlySpeedCm * Fast * Seconds);
	}
}

// Следующий в строю на той же стороне или ближайший в строю на другой.
void AProbeBattle::WatchFighter(bool bOtherSide)
{
	callsign_view View{};
	Bridge->look(Battle, &View);
	const int32 Count = static_cast<int32>(View.fighters);
	if (WatchedFighter >= Count) return;
	const callsign_fighter& Old = View.now[WatchedFighter];
	int32 Found = INDEX_NONE;
	double Best = TNumericLimits<double>::Max();
	for (int32 Step = 1; Step < Count; ++Step)
	{
		const int32 I = (WatchedFighter + Step) % Count;
		const callsign_fighter& F = View.now[I];
		if (!F.active || (F.side != Old.side) != bOtherSide) continue;
		const double Distance = bOtherSide ? FVector2D(F.position[0] - Old.position[0], F.position[1] - Old.position[1]).Size() : Step;
		if (Distance < Best)
		{
			Best = Distance;
			Found = I;
		}
	}
	if (Found == INDEX_NONE) return;
	WatchedFighter = Found;
	if (WatchView != EWatchView::Fighter)
	{
		WatchView = EWatchView::Fighter;
		WatchDistance = 1000.0;
		WatchLook.Pitch = -25.0;
	}
	WatchLook.Yaw = View.now[Found].side == 0 ? -90.0 : 90.0;  // в сторону противника
}

void AProbeBattle::WatchPlaceCamera()
{
	APlayerController* Player = GetWorld()->GetFirstPlayerController();
	if (Player && Player->GetViewTarget() != Camera) Player->SetViewTarget(Camera);
	if (WatchView == EWatchView::Top || WatchView == EWatchView::Command)
	{
		CurrentCamera = WatchView == EWatchView::Top ? 0 : 1;
		MoveCamera();
		return;
	}
	if (WatchView == EWatchView::Fighter) WatchPlace = WatchedPlace + FVector(0.0, 0.0, 100.0) - WatchLook.Vector() * WatchDistance;
	Camera->SetActorLocationAndRotation(WatchPlace, WatchLook);
}

TArray<FString> AProbeBattle::WatchNumbers() const
{
	TArray<FString> Lines;
	if (bFailed || !Battle) return Lines;
	if (BattleBegan < 0.0)
	{
		Lines.Add(TEXT("Готовлю картинку, бой сейчас начнётся. Первый раз это занимает минуты."));
		return Lines;
	}
	const int32 Seconds = static_cast<int32>(FPlatformTime::Seconds() - BattleBegan);
	const int32 State = Bridge->finished(Battle);
	Lines.Add(State == 2 ? FString(TEXT("Расчёт боя оборвался ошибкой")) : State == 1 ? FString(TEXT("Бой закончен"))
		: FString::Printf(TEXT("Бой идёт %d:%02d.  В строю: свои (синие) %d из %d, чужие (красные) %d из %d"), Seconds / 60, Seconds % 60, InRanks[0], OfAll[0], InRanks[1], OfAll[1]));
	Lines.Add(FString::Printf(TEXT("Кадров в секунду: %s%s.  Кадр %s мс, самый долгий %s"), *Number(ShownFps, 0), GEngine->GetMaxFPS() > 0.0f ? TEXT(" (предел 60)") : TEXT(""),
		*Number(ShownFps > 0.0 ? 1000.0 / ShownFps : 0.0), *Number(ShownLongestMs)));
	Lines.Add(FString::Printf(TEXT("Видеокарта: %s мс на кадр.  Игра %s, рисование %s"), *Number(ShownGpuMs), *Number(ShownGameMs), *Number(ShownRenderMs)));
	Lines.Add(FString::Printf(TEXT("Процессор: занято ядер %s из %d"), *Number(ShownCores), FPlatformMisc::NumberOfCoresIncludingHyperthreads()));
	double Sum = 0.0, Longest = 0.0;
	for (const FWatchStep& Step : WatchSteps)
	{
		Sum += Step.Ms;
		Longest = FMath::Max(Longest, Step.Ms);
	}
	Lines.Add(FString::Printf(TEXT("Расчёт боя, шаг за 5 секунд: в среднем %s мс, самый долгий %s из 50"), *Number(WatchSteps.Num() > 0 ? Sum / WatchSteps.Num() : 0.0), *Number(Longest)));
	Lines.Add(FString::Printf(TEXT("За весь бой: самый долгий шаг %s мс, не уложилось шагов %d"), *Number(WorstStepMs), LateSteps));
	return Lines;
}

TArray<FString> AProbeBattle::WatchKeys() const
{
	if (!bShowKeys) return {TEXT("H: показать клавиши.  Esc: закрыть")};
	return {
		TEXT("1 весь бой сверху.  2 вид командира.  3 из-за плеча бойца"),
		TEXT("Tab следующий боец.  4 боец другой стороны.  Колесо: ближе и дальше"),
		TEXT("Мышь: смотреть.  WASD или стрелки: лететь.  E вверх, Q вниз, Shift быстрее"),
		TEXT("F предел 60 кадров.  H спрятать клавиши.  Esc закрыть"),
	};
}
