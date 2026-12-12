#include "ERMapBallot.h"
#include "ERMapCatalog.h"
#include "ERProceduralMap.h"
#include "ERMapTemplate.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Base64.h"
#include "Misc/Compression.h"
#include "Misc/PackageName.h"

namespace ERMapBallot
{
bool Decode(const FString& Preview, TArray<uint8>& Tiles)
{
    TArray<uint8> Bytes;
    Tiles.SetNumUninitialized(Resolution * Resolution);
    return FBase64::Decode(Preview, Bytes) && !Bytes.IsEmpty() &&
        FCompression::UncompressMemory(NAME_Zlib, Tiles.GetData(), Tiles.Num(), Bytes.GetData(), Bytes.Num()) &&
        !Tiles.ContainsByPredicate([](uint8 Tile) { return Tile >= Count; });
}

void ApplyLayoutOptions(FERProceduralConfig& Config, const FString& Options)
{
    Config.Floors = UGameplayStatics::GetIntOption(Options, TEXT("MapFloors"), Config.Floors);
    Config.RoomCount = UGameplayStatics::GetIntOption(Options, TEXT("MapRooms"), Config.RoomCount);
    Config.AdditionalMaterials = UGameplayStatics::GetIntOption(Options, TEXT("MapMaterials"), Config.AdditionalMaterials) != 0;
    Config.WindowGlass = UGameplayStatics::GetIntOption(Options, TEXT("MapGlass"), Config.WindowGlass) != 0;
}

bool BuildPreview(FERMapOption& Option, int32 TeamSize, const FString& Options)
{
    const FString Id = FPackageName::GetShortName(ERMaps::At(Option.MapIndex).Package).RightChop(2);
    FERProceduralConfig Config;
    Config.TemplateAsset = LoadObject<UERMapTemplate>(nullptr, *(TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_") + Id));
    if (!Config.TemplateAsset) return false;
    Config.ExpectedTeamSize = TeamSize;
    Config.Seed = Option.Seed;
    ApplyLayoutOptions(Config, Options);
    FERProceduralLayout Layout;
    if (!ERProcedural::Build(Config, FERBlockRoomConfig(), Layout)) return false;

    const FVector Half = Layout.ArenaSize * .5;
    if (Half.X <= 0 || Half.Y <= 0) return false;
    Option.Metres = FIntPoint(FMath::RoundToInt32(Half.X / 50), FMath::RoundToInt32(Half.Y / 50));
    const double Step = FMath::Max(Half.X, Half.Y) * 2 / (Resolution - 8);
    constexpr double Mid = (Resolution - 1) * .5;
    TArray<uint8> Tiles;
    Tiles.Init(Outside, Resolution * Resolution);
    // Use the exposed relief on Rocky, where walls alone miss the ridge and terraces.
    const bool Relief = Layout.RockyCoverOnly && !Layout.TerrainHeights.IsEmpty() && !Layout.AlphaSpawns.IsEmpty();
    const double Base = Relief ? ERProcedural::GroundHeight(Layout, FVector2D(Layout.AlphaSpawns[0].GetLocation())) : 0.;
    for (int32 Y = 0; Y < Resolution; ++Y)
        for (int32 X = 0; X < Resolution; ++X)
        {
            const FVector2D P((X - Mid) * Step, (Y - Mid) * Step);
            if (FMath::Abs(P.X) > Half.X || FMath::Abs(P.Y) > Half.Y) continue;
            if (Layout.CircularArena && (FMath::Square(P.X / Half.X) + FMath::Square(P.Y / Half.Y) > 1)) continue;
            const double Height = Relief ? ERProcedural::GroundHeight(Layout, P) - Base : 0.;
            Tiles[Y * Resolution + X] = Layout.VillageGeography && ERProcedural::VillageGeographyWaterDepth(Layout, P) > 0
                ? Water : Height > 420 ? Structure : Height > 140 ? Low : Ground;
        }

    // Project local oriented boxes into the map plane. Keep even narrow walls legible.
    auto Stamp = [&](FVector Center, FVector Extent, double Yaw, uint8 Tile, bool Round = false)
    {
        const double Angle = FMath::DegreesToRadians(Yaw);
        const double C = FMath::Cos(Angle), S = FMath::Sin(Angle);
        const double CX = Center.X / Step + Mid, CY = Center.Y / Step + Mid;
        const double RX = FMath::Max(.72, Extent.X / Step), RY = FMath::Max(.72, Extent.Y / Step);
        const double DX = FMath::Abs(C) * RX + FMath::Abs(S) * RY;
        const double DY = FMath::Abs(S) * RX + FMath::Abs(C) * RY;
        const int32 X0 = FMath::Max(0, FMath::CeilToInt32(CX - DX)), X1 = FMath::Min(Resolution - 1, FMath::FloorToInt32(CX + DX));
        const int32 Y0 = FMath::Max(0, FMath::CeilToInt32(CY - DY)), Y1 = FMath::Min(Resolution - 1, FMath::FloorToInt32(CY + DY));
        for (int32 Y = Y0; Y <= Y1; ++Y)
            for (int32 X = X0; X <= X1; ++X)
            {
                uint8& Pixel = Tiles[Y * Resolution + X];
                if (Pixel == Outside || Pixel >= Tile) continue;
                const double U = ((X - CX) * C + (Y - CY) * S) / RX;
                const double V = ((Y - CY) * C - (X - CX) * S) / RY;
                if (Round ? U * U + V * V <= 1 : (FMath::Abs(U) <= 1 && FMath::Abs(V) <= 1)) Pixel = Tile;
            }
    };
    for (const FBox& Box : Layout.PoolWater)
        Stamp(Layout.WaterFrame.RotateVector(Box.GetCenter()), Box.GetExtent(), Layout.WaterFrame.Rotator().Yaw, Water);
    for (const auto& Rock : Layout.Boulders)
        Stamp(Rock.Center, Rock.Radii, Rock.Yaw, Rock.Radii.Z > 200 ? Structure : Low, true);
    for (const auto& Rock : Layout.Crags)
        Stamp(Rock.Center, Rock.Half, Rock.Yaw, Rock.Half.Z > 200 ? High : Structure, true);
    auto Building = [&](FVector Center, FVector Extent, double Yaw)
    {
        // The training hall has one continuous lid. Cut below it to expose the playable floor.
        if (Layout.IndoorCeiling > 0 && Center.Z - Extent.Z >= Layout.IndoorCeiling - 1) return;
        const double Height = Center.Z + Extent.Z - ERProcedural::GroundHeight(Layout, FVector2D(Center));
        if (Height > 45 && FMath::Max(Extent.X, Extent.Y) >= 30)
            Stamp(Center, Extent, Yaw, Height > 450 ? High : Height > 170 ? Structure : Low);
    };
    for (const auto& Panel : Layout.Panels)
        Building(Panel.Transform.TransformPosition(Panel.Size * .5), Panel.Size * .5, Panel.Transform.Rotator().Yaw);
    for (const auto& Piece : Layout.FixedPieces)
        if (!Piece.VisualOnly && !Piece.CollisionOnly && !Piece.PawnBarrier)
            Building(Piece.Transform.GetLocation(), Piece.Transform.GetScale3D().GetAbs() * 50, Piece.Transform.Rotator().Yaw);
    for (const auto& Spot : Layout.AlphaSpawns) Stamp(Spot.GetLocation(), FVector(3 * Step), 0, Alpha, true);
    for (const auto& Spot : Layout.OmegaSpawns) Stamp(Spot.GetLocation(), FVector(3 * Step), 0, Omega, true);

    int32 Size = FCompression::CompressMemoryBound(NAME_Zlib, Tiles.Num());
    TArray<uint8> Bytes;
    Bytes.SetNumUninitialized(Size);
    if (!FCompression::CompressMemory(NAME_Zlib, Bytes.GetData(), Size, Tiles.GetData(), Tiles.Num())) return false;
    Option.Preview = FBase64::Encode(Bytes.GetData(), Size);
    return true;
}
}
