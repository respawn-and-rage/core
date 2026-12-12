#include "ERInterfaceStyle.h"
#include "ERMapCatalog.h"
#include "ERMatch.h"
#include "ERPlayerController.h"
#include "Algo/Count.h"
#include "Brushes/SlateDynamicImageBrush.h"
#include "Engine/GameViewportClient.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace ERMapBallot
{
namespace
{
const FLinearColor Ink(.008f, .014f, .024f);
const FLinearColor Card(.022f, .038f, .058f);
const FLinearColor Subtle(.46f, .59f, .69f);
const FLinearColor Gold(1.f, .68f, .14f);
const FLinearColor Blue(.19f, .61f, 1.f);
const FLinearColor Orange(1.f, .38f, .12f);

TSharedRef<STextBlock> Caption(const FString& Text, int32 Size, FLinearColor Color = FLinearColor::White)
{
    return SNew(STextBlock).Text(FText::FromString(Text)).Font(ERInterface::Font(Size))
        .ColorAndOpacity(Color).OverflowPolicy(ETextOverflowPolicy::Ellipsis);
}

TSharedPtr<FSlateDynamicImageBrush> PlanImage(const FERMapOption& Option, uint32 BallotId, int32 Slot)
{
    TArray<uint8> Tiles;
    if (!FApp::CanEverRender() || !Decode(Option.Preview, Tiles)) return {};
    static const FColor Palette[] = {
        {18, 30, 43}, {59, 81, 93}, {28, 136, 164}, {112, 137, 142},
        {186, 200, 190}, {248, 239, 209}, {55, 169, 255}, {255, 127, 48}
    };
    static_assert(UE_ARRAY_COUNT(Palette) == Count);
    TArray<uint8> Pixels;
    Pixels.SetNumUninitialized(Tiles.Num() * sizeof(FColor));
    for (int32 I = 0; I < Tiles.Num(); ++I)
    {
        const int32 X = I % Resolution, Y = I / Resolution;
        const uint8 Tile = Tiles[I];
        FColor Color = Palette[Tile];
        if (Tile == Outside && (X % 16 == 0 || Y % 16 == 0)) Color = FColor(26, 42, 56);
        if (X > 0 && Y > 0 && Tile != Outside && Tile < Alpha)
        {
            const uint8 Neighbour = Tiles[I - Resolution - 1];
            if (Neighbour > Tile && Neighbour < Alpha) Color = FColor(uint8(Color.R * 2 / 3), uint8(Color.G * 2 / 3), uint8(Color.B * 2 / 3));
            else if (Neighbour < Tile && Tile >= Structure) Color = FColor(236, 238, 224);
        }
        FMemory::Memcpy(Pixels.GetData() + I * sizeof(FColor), &Color, sizeof(FColor));
    }
    const FName Resource(*FString::Printf(TEXT("MapVote_%u_%d"), BallotId, Slot));
    return FSlateDynamicImageBrush::CreateWithImageData(Resource, FVector2D(Resolution), Pixels);
}

TSharedRef<SWidget> TeamPanel(const AERGameState& State, EERTeam Team, int32 LocalId)
{
    const bool IsAlpha = Team == EERTeam::Alpha;
    const bool Skulls = State.MatchMode == EERMatchMode::SkullHunt;
    const FLinearColor Tint = IsAlpha ? Blue : Orange;
    const auto* White = FCoreStyle::Get().GetBrush("WhiteBrush");
    int32 Entries = 0;
    for (const auto& Standing : State.FinalStandings) if (Standing.Team == Team) ++Entries;
    const int32 Size = Entries > 5 ? 13 : 16;
    const auto Row = [&](const FERFinalStanding* Player, int32 Rank)
    {
        auto Line = SNew(SHorizontalBox);
        const bool Self = Player && LocalId == Player->PlayerId;
        const FLinearColor Color = Self ? Gold : Player ? FLinearColor::White : Subtle;
        const FString Name = Player ? FString::Printf(TEXT("%02d    %s%s"), Rank, *Player->PlayerName,
            Player->bBot ? TEXT("   ·   BOT") : Self ? TEXT("   ·   YOU") : TEXT("")) : TEXT("PLAYER");
        Line->AddSlot().FillWidth(1).VAlign(VAlign_Center)[Caption(Name, Size, Color)];
        const auto Column = [&](const TCHAR* Title, int32 Value)
        {
            Line->AddSlot().AutoWidth().VAlign(VAlign_Center)
                [SNew(SBox).WidthOverride(67).HAlign(HAlign_Center)[Caption(Player ? FString::FromInt(Value) : FString(Title), Size, Color)]];
        };
        Column(TEXT("K"), Player ? Player->Kills : 0);
        Column(TEXT("D"), Player ? Player->Deaths : 0);
        Column(TEXT("TK"), Player ? Player->TeamKills : 0);
        if (Skulls) Column(TEXT("SKULLS"), Player ? Player->Skulls : 0);
        return SNew(SBorder).BorderImage(White).Padding(12, 0)
            .BorderBackgroundColor(Self ? FLinearColor(.12f,.09f,.04f) : Rank % 2 == 0 ? Card : Ink)[Line];
    };
    auto List = SNew(SScrollBox).ScrollBarThickness(FVector2D(4,4));
    int32 Rank = 0;
    for (const auto& Player : State.FinalStandings)
        if (Player.Team == Team) List->AddSlot()[Row(&Player, ++Rank)];
    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(SBorder).BorderImage(White).BorderBackgroundColor(Tint.CopyWithNewOpacity(.18f)).Padding(12, 0)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1)[Caption(IsAlpha ? TEXT("ALPHA") : TEXT("OMEGA"), 23, Tint)]
                + SHorizontalBox::Slot().AutoWidth()[Caption(FString::FromInt(IsAlpha ? State.AlphaScore : State.OmegaScore), 23)]
            ]
        ]
        + SVerticalBox::Slot().AutoHeight()[Row(nullptr, 0)]
        + SVerticalBox::Slot().FillHeight(1)[List];
}
}
}

void AERPlayerController::ShowMapBallot(const AERGameState& State)
{
    using namespace ERMapBallot;
    const auto* White = FCoreStyle::Get().GetBrush("WhiteBrush");
    const auto* Local = GetPlayerState<AERPlayerState>();
    const TWeakObjectPtr<const AERGameState> Scores(&State);
    const TWeakObjectPtr<AERPlayerController> PC(this);
    const bool Results = !State.bLobby;
    auto Body = SNew(SVerticalBox);
    if (Results)
    {
        const TCHAR* Outcome = State.Winner == EERTeam::Alpha ? TEXT("ALPHA WINS") :
            State.Winner == EERTeam::Omega ? TEXT("OMEGA WINS") : TEXT("DRAW");
        Body->AddSlot().AutoHeight()
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth()[Caption(Outcome, 30)]
            + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(20,0)[Caption(ERMatchModes::Label(State.MatchMode), 18, Subtle)]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [
                SNew(SButton).ButtonStyle(FCoreStyle::Get(), "NoBorder").ContentPadding(FMargin(8,0))
                .OnClicked_Lambda([PC] { if (PC.IsValid()) PC->OpenMatchGraph(); return FReply::Handled(); })
                [Caption(TEXT("F2   COMBAT GRAPH"), 17, Gold)]
            ]
        ];
        auto Teams = SNew(SHorizontalBox);
        for (EERTeam Team : {EERTeam::Alpha, EERTeam::Omega})
            Teams->AddSlot().FillWidth(1).Padding(Team == EERTeam::Alpha ? FMargin(0,0,9,0) : FMargin(9,0,0,0))
                [TeamPanel(State, Team, Local ? Local->GetPlayerId() : INDEX_NONE)];
        Body->AddSlot().FillHeight(1).Padding(0, 0, 0, 8)[Teams];
    }
    else Body->AddSlot().AutoHeight()[Caption(FString(ERMatchModes::Label(State.MatchMode)).ToUpper(), 21, Gold)];

    Body->AddSlot().AutoHeight()
    [
        SNew(SHorizontalBox)
        + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Caption(Results ? TEXT("VOTE FOR THE NEXT MAP") : TEXT("VOTE FOR THE FIRST MAP"), Results ? 26 : 36)]
        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
        [
            SNew(STextBlock).Font(ERInterface::Font(Results ? 26 : 36)).ColorAndOpacity(Gold)
            .Text_Lambda([Scores]
            {
                if (!Scores.IsValid() || !Scores->IsVoting()) return FText::FromString(TEXT("VOTING CLOSED"));
                const int32 Time = FMath::Clamp(FMath::CeilToInt32(Scores->RestartServerTime - Scores->GetServerWorldTimeSeconds()), 1, Seconds);
                return FText::FromString(FString::Printf(TEXT("00:%02d"), Time));
            })
        ]
    ];
    auto Options = SNew(SHorizontalBox);
    // Leave room for eight visible rows per side on a standard full server.
    int32 AlphaRows = 0;
    for (const auto& Standing : State.FinalStandings) if (Standing.Team == EERTeam::Alpha) ++AlphaRows;
    const int32 Rows = FMath::Max(AlphaRows, State.FinalStandings.Num() - AlphaRows);
    const float Side = Results ? (Rows > 5 ? 164.f : 218.f) : 352.f;
    for (int32 Slot = 0; Slot < State.MapOptions.Num(); ++Slot)
    {
        const auto& Option = State.MapOptions[Slot];
        const auto Image = PlanImage(Option, State.BallotId, Slot);
        const auto Selected = [PC, Slot]
        {
            const auto* PS = PC.IsValid() ? PC->GetPlayerState<AERPlayerState>() : nullptr;
            return PS && PS->MapVote == Slot;
        };
        const auto Button = SNew(SButton).ButtonStyle(FCoreStyle::Get(), "NoBorder").ContentPadding(0)
            .HAlign(HAlign_Fill).Cursor(EMouseCursor::Hand)
            .IsEnabled_Lambda([PC, Scores]
            {
                const auto* PS = PC.IsValid() ? PC->GetPlayerState<AERPlayerState>() : nullptr;
                return PS && PS->CanVoteInLobby() && Scores.IsValid() && Scores->IsVoting();
            })
            .OnClicked_Lambda([PC, Id = State.BallotId, Slot]
            {
                if (PC.IsValid()) PC->ServerMapVote(Id, Slot);
                return FReply::Handled();
            });
        if (Slot == 0) MenuFocusWidget = Button;
        const TWeakPtr<SButton> Hover = Button;
        Button->SetContent(
            SNew(SBorder).BorderImage(White).Padding(2)
            .BorderBackgroundColor_Lambda([Hover, Selected]
            {
                const auto Item = Hover.Pin();
                return Selected() ? Gold : Item && Item->IsHovered() ? Subtle : FLinearColor(.06f,.10f,.14f);
            })
            [
                SNew(SBorder).BorderImage(White).BorderBackgroundColor(Card).Padding(9, 4)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().FillWidth(1)[Caption(ERMaps::At(Option.MapIndex).Label, 23)]
                        + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                        [Caption(FString::Printf(TEXT("%d × %d m"), Option.Metres.X, Option.Metres.Y), 16, Subtle)]
                    ]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
                    [
                        SNew(SBox).WidthOverride(Side).HeightOverride(Side)
                        [SNew(SImage).Image_Lambda([Image]() -> const FSlateBrush* { return Image.Get(); })]
                    ]
                    + SVerticalBox::Slot().AutoHeight().Padding(2, 4, 2, 0)
                    [
                        SNew(SHorizontalBox)
                        + SHorizontalBox::Slot().FillWidth(1)
                        [
                            SNew(STextBlock).Font(ERInterface::Font(20))
                            .Text_Lambda([Scores, Slot]
                            {
                                const int32 Votes = Scores.IsValid() ? Algo::Count(Scores->MapVotes(), Slot) : 0;
                                return FText::FromString(FString::Printf(TEXT("%d VOTE%s"), Votes, Votes == 1 ? TEXT("") : TEXT("S")));
                            })
                        ]
                        + SHorizontalBox::Slot().AutoWidth()
                        [
                            SNew(STextBlock).Font(ERInterface::Font(20)).ColorAndOpacity(Gold)
                                .Text_Lambda([Selected] { return FText::FromString(Selected() ? TEXT("YOUR VOTE") : TEXT("VOTE")); })
                        ]
                    ]
                ]
            ]);
        Options->AddSlot().FillWidth(1).Padding(Slot == 0 ? 0.f : 16.f, 0, 0, 0)[Button];
    }
    Body->AddSlot().AutoHeight()[Options];
    Body->AddSlot().AutoHeight().Padding(0, 7, 0, 0)
    [
        SNew(SHorizontalBox)
        + SHorizontalBox::Slot().FillWidth(1)[Caption(TEXT("Select a map to vote or change your choice. Ties are decided at random."), 16, Subtle)]
        + SHorizontalBox::Slot().AutoWidth()[Caption(TEXT("ALPHA SPAWNS"), 16, Blue)]
        + SHorizontalBox::Slot().AutoWidth().Padding(20,0,0,0)[Caption(TEXT("OMEGA SPAWNS"), 16, Orange)]
    ];
    MenuWidget = SNew(SBorder).BorderImage(White).BorderBackgroundColor(Ink).Padding(12)
    [
        SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
        [
            SNew(SBox).WidthOverride(1200).HeightOverride(660).VAlign(Results ? VAlign_Fill : VAlign_Center)[SNew(SBox).Padding(15,0)[Body]]
        ]
    ];
    GetWorld()->GetGameViewport()->AddViewportWidgetContent(MenuWidget.ToSharedRef(), 20);
}
