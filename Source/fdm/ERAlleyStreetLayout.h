#pragma once

struct FERCellSettings;
struct FERProceduralConfig;
struct FERProceduralLayout;

namespace ERAlleyStreetLayout
{
    bool Build(const FERProceduralConfig& Config, FERProceduralLayout& Out, const FERCellSettings& Cells);
}
