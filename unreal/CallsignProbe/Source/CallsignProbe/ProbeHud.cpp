#include "ProbeHud.h"

#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Font.h"
#include "EngineUtils.h"
#include "Fonts/SlateFontInfo.h"
#include "ProbeBattle.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	constexpr double LineHeight = 27.0;
	constexpr double Margin = 16.0;
	constexpr double BoxWidth = 700.0;
}

AProbeHud::AProbeHud()
{
	static ConstructorHelpers::FObjectFinder<UFont> Roboto(TEXT("/Engine/EngineFonts/Roboto.Roboto"));
	Font = Roboto.Object;
}

void AProbeHud::DrawHUD()
{
	Super::DrawHUD();
	const TActorIterator<AProbeBattle> Battle(GetWorld());
	if (!Canvas || !Battle) return;
	const double Scale = Canvas->SizeY / 1200.0;
	DrawLines(Battle->WatchNumbers(), Margin * Scale, Scale);
	const TArray<FString> Keys = Battle->WatchKeys();
	DrawLines(Keys, Canvas->SizeY - (Keys.Num() * LineHeight + Margin * 3.0) * Scale, Scale);
}

void AProbeHud::DrawLines(const TArray<FString>& Lines, double Top, double Scale)
{
	if (Lines.IsEmpty()) return;
	const double Left = Margin * Scale;
	FCanvasTileItem Box(FVector2D(Left, Top), FVector2D(BoxWidth, Lines.Num() * LineHeight + Margin * 2.0) * Scale, FLinearColor(0.0f, 0.0f, 0.0f, 0.55f));
	Box.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Box);
	const FSlateFontInfo Letters(Font, 14.0f * static_cast<float>(Scale));
	for (int32 I = 0; I < Lines.Num(); ++I)
	{
		FCanvasTextItem Text(FVector2D(Left + Margin * Scale, Top + (Margin + I * LineHeight) * Scale), FText::FromString(Lines[I]), Letters, FLinearColor::White);
		Canvas->DrawItem(Text);
	}
}
