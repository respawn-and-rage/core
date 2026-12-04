#pragma once

struct FERCellSettings;
struct FERProceduralConfig;
struct FERProceduralLayout;

namespace ERAlleyGraphLayout
{
    bool ExportObj(const FERProceduralLayout& Layout);
    bool BuildDistricts(const FERProceduralConfig& Config,FERProceduralLayout& Out,const FERCellSettings& Cells);
    bool BuildGalleria(const FERProceduralConfig& Config,FERProceduralLayout& Out,const FERCellSettings& Cells);
    bool Build(const FERProceduralConfig& Config, FERProceduralLayout& Out, const FERCellSettings& Cells);
}
