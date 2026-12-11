# gdi32.spec - w16's GDI32.DLL for its own Win32s (tools/mkthunk32.py;
# ARCHITECTURE.md 12.23a). Which functions Win32s 1.30c has, and which of
# them are stubs (last error 78h), as W32ALL found them on Windows 3.1
# (docs/notes/win32s-sweep-handover.md). "local": written by hand (gdi32.c).

module GDI

# ---- device contexts ----
CreateDCA           w CREATEDC s s s D
CreateICA           w CREATEIC s s s D
CreateCompatibleDC  w CREATECOMPATIBLEDC w
DeleteDC            w DELETEDC w
ResetDCA            w RESETDC w D
SaveDC              i SAVEDC w
RestoreDC           w RESTOREDC w w
GetDeviceCaps       i GETDEVICECAPS w w
local GetDCOrgEx
local GdiFlush

# ---- attributes ----
GetBkColor          l GETBKCOLOR w
SetBkColor          l SETBKCOLOR w l
GetBkMode           i GETBKMODE w
SetBkMode           i SETBKMODE w w
GetTextColor        l GETTEXTCOLOR w
SetTextColor        l SETTEXTCOLOR w l
GetTextAlign        w GETTEXTALIGN w
SetTextAlign        w SETTEXTALIGN w w
GetTextCharacterExtra i GETTEXTCHARACTEREXTRA w
SetTextCharacterExtra i SETTEXTCHARACTEREXTRA w w
SetTextJustification i SETTEXTJUSTIFICATION w w w
GetROP2             i GETROP2 w
SetROP2             i SETROP2 w w
GetPolyFillMode     i GETPOLYFILLMODE w
SetPolyFillMode     i SETPOLYFILLMODE w w
GetStretchBltMode   i GETSTRETCHBLTMODE w
SetStretchBltMode   i SETSTRETCHBLTMODE w w
GetMapMode          i GETMAPMODE w
SetMapMode          i SETMAPMODE w w
SetMapperFlags      l SETMAPPERFLAGS w l
local GetGraphicsMode
local57 SetGraphicsMode
GetBrushOrgEx       w GETBRUSHORGEX w p
local SetBrushOrgEx
local FixBrushOrgEx
GetCurrentPositionEx w GETCURRENTPOSITIONEX w p
GetBoundsRect       w GETBOUNDSRECT w r w
SetBoundsRect       w SETBOUNDSRECT w R w

# ---- coordinates ----
GetViewportExtEx    w GETVIEWPORTEXTEX w p
GetViewportOrgEx    w GETVIEWPORTORGEX w p
GetWindowExtEx      w GETWINDOWEXTEX w p
GetWindowOrgEx      w GETWINDOWORGEX w p
SetViewportExtEx    w SETVIEWPORTEXTEX w w w p
SetViewportOrgEx    w SETVIEWPORTORGEX w w w p
SetWindowExtEx      w SETWINDOWEXTEX w w w p
SetWindowOrgEx      w SETWINDOWORGEX w w w p
OffsetViewportOrgEx w OFFSETVIEWPORTORGEX w w w p
OffsetWindowOrgEx   w OFFSETWINDOWORGEX w w w p
ScaleViewportExtEx  w SCALEVIEWPORTEXTEX w w w w w p
ScaleWindowExtEx    w SCALEWINDOWEXTEX w w w w w p
DPtoLP              w DPTOLP w a@2 w
LPtoDP              w LPTODP w a@2 w
GetAspectRatioFilterEx w GETASPECTRATIOFILTEREX w p

# ---- objects ----
GetStockObject      w GETSTOCKOBJECT w
SelectObject        w SELECTOBJECT w w
DeleteObject        w DELETEOBJECT w
UnrealizeObject     w UNREALIZEOBJECT w
local57 GetObjectA
local57 EnumObjects
CreatePen           w CREATEPEN w w l
local CreatePenIndirect
CreateSolidBrush    w CREATESOLIDBRUSH l
CreateHatchBrush    w CREATEHATCHBRUSH w l
CreatePatternBrush  w CREATEPATTERNBRUSH w
local CreateBrushIndirect
local57 CreateDIBPatternBrush

# ---- bitmaps ----
local CreateBitmap
local CreateBitmapIndirect
CreateCompatibleBitmap w CREATECOMPATIBLEBITMAP w w w
CreateDiscardableBitmap w CREATEDISCARDABLEBITMAP w w w
local57 CreateDIBitmap
GetBitmapBits       l GETBITMAPBITS w l b@1
SetBitmapBits       l SETBITMAPBITS w l b@1
GetBitmapDimensionEx w GETBITMAPDIMENSIONEX w p
SetBitmapDimensionEx w SETBITMAPDIMENSIONEX w w w p
local57 GetDIBits
local57 SetDIBits
local57 SetDIBitsToDevice
local57 StretchDIBits
BitBlt              w BITBLT w w w w w w w w l
StretchBlt          w STRETCHBLT w w w w w w w w w w l
PatBlt              w PATBLT w w w w w l

# ---- drawing ----
MoveToEx            w MOVETOEX w w w p
LineTo              w LINETO w w w
Polyline            w POLYLINE w a@2 w
Polygon             w POLYGON w a@2 w
local57 PolyPolygon
Rectangle           w RECTANGLE w w w w w
RoundRect           w ROUNDRECT w w w w w w w
Ellipse             w ELLIPSE w w w w w
Arc                 w ARC w w w w w w w w w
Chord               w CHORD w w w w w w w w w
Pie                 w PIE w w w w w w w w w
local LineDDA
GetPixel            l GETPIXEL w w w
SetPixel            l SETPIXEL w w w l
FloodFill           w FLOODFILL w w w l
ExtFloodFill        w EXTFLOODFILL w w w l w

# ---- regions and clipping ----
CreateRectRgn       w CREATERECTRGN w w w w
CreateRectRgnIndirect w CREATERECTRGNINDIRECT R
CreateRoundRectRgn  w CREATEROUNDRECTRGN w w w w w w
CreateEllipticRgn   w CREATEELLIPTICRGN w w w w
CreateEllipticRgnIndirect w CREATEELLIPTICRGNINDIRECT R
CreatePolygonRgn    w CREATEPOLYGONRGN a@1 w w
local57 CreatePolyPolygonRgn
SetRectRgn          t SETRECTRGN w w w w w
CombineRgn          i COMBINERGN w w w w
EqualRgn            w EQUALRGN w w
OffsetRgn           i OFFSETRGN w w w
GetRgnBox           i GETRGNBOX w r
PtInRegion          w PTINREGION w w w
RectInRegion        w RECTINREGION w R
FillRgn             w FILLRGN w w w
FrameRgn            w FRAMERGN w w w w w
InvertRgn           w INVERTRGN w w
PaintRgn            w PAINTRGN w w
SelectClipRgn       i SELECTCLIPRGN w w
GetClipBox          i GETCLIPBOX w r
ExcludeClipRect     i EXCLUDECLIPRECT w w w w w
IntersectClipRect   i INTERSECTCLIPRECT w w w w w
OffsetClipRgn       i OFFSETCLIPRGN w w w
PtVisible           w PTVISIBLE w w w
RectVisible         w RECTVISIBLE w R

# ---- text and fonts ----
TextOutA            w TEXTOUT w w w b@4 w
ExtTextOutA         w EXTTEXTOUT w w w w R b@6 w A@6
GetTextExtentPointA w GETTEXTEXTENTPOINT w b@2 w p
GetTextFaceA        i GETTEXTFACE w w b@1
local57 GetTextMetricsA
local57 GetOutlineTextMetricsA
local57 GetCharWidthA
local57 GetCharABCWidthsA
local57 GetKerningPairsA
local57 GetGlyphOutlineA
GetFontData         l GETFONTDATA w l l b@4 l
GetRasterizerCaps   w GETRASTERIZERCAPS b@1 w
CreateFontA         w CREATEFONT w w w w w w w w w w w w w s
local CreateFontIndirectA
local57 EnumFontsA
local57 EnumFontFamiliesA
AddFontResourceA    i ADDFONTRESOURCE s
RemoveFontResourceA w REMOVEFONTRESOURCE s
CreateScalableFontResourceA w CREATESCALABLEFONTRESOURCE w s s s

# ---- palettes and colours ----
local57 CreatePalette
local CreateHalftonePalette
SelectPalette       w USER.SELECTPALETTE w w w
RealizePalette      w USER.REALIZEPALETTE w
ResizePalette       w RESIZEPALETTE w w
AnimatePalette      t ANIMATEPALETTE w w w b@2*4
GetPaletteEntries   w GETPALETTEENTRIES w w w b@2*4
SetPaletteEntries   w SETPALETTEENTRIES w w w b@2*4
GetSystemPaletteEntries w GETSYSTEMPALETTEENTRIES w w w b@2*4
GetSystemPaletteUse w GETSYSTEMPALETTEUSE w
SetSystemPaletteUse w SETSYSTEMPALETTEUSE w w
GetNearestColor     l GETNEARESTCOLOR w l
GetNearestPaletteIndex w GETNEARESTPALETTEINDEX w l
UpdateColors        i UPDATECOLORS w

# ---- metafiles ----
CreateMetaFileA     w CREATEMETAFILE s
CloseMetaFile       w CLOSEMETAFILE w
CopyMetaFileA       w COPYMETAFILE w s
DeleteMetaFile      w DELETEMETAFILE w
GetMetaFileA        w GETMETAFILE s
PlayMetaFile        w PLAYMETAFILE w w
local PlayMetaFileRecord
local57 EnumMetaFile
local57 GetMetaFileBitsEx
local57 SetMetaFileBitsEx

# ---- printing ----
local57 StartDocA
EndDoc              i0 ENDDOC w
StartPage           i0 STARTPAGE w
EndPage             i ENDPAGE w
AbortDoc            i ABORTDOC w
local57 SetAbortProc
local57 Escape
local57 ExtEscape

# ---- Win32s's own stubs (last error 78h) ----
stub AbortPath
stub AddFontResourceW
stub AngleArc
stub ArcTo
stub BeginPath
stub CancelDC
stub CheckColorsInGamut
stub ChoosePixelFormat
stub CloseEnhMetaFile
stub CloseFigure
stub ColorMatchToTarget
stub CombineTransform
stub CopyEnhMetaFileA
stub CopyEnhMetaFileW
stub CopyMetaFileW
stub CreateColorSpaceA
stub CreateColorSpaceW
stub CreateDCW
stub CreateDIBPatternBrushPt
stub CreateDIBSection
stub CreateEnhMetaFileA
stub CreateEnhMetaFileW
stub CreateFontIndirectW
stub CreateFontW
stub CreateICW
stub CreateMetaFileW
stub CreateScalableFontResourceW
stub DeleteColorSpace
stub DeleteEnhMetaFile
stub DescribePixelFormat
stub DrawEscape
stub EndPath
stub EnumEnhMetaFile
stub EnumFontFamiliesExA
stub EnumFontFamiliesExW
stub EnumFontFamiliesW
stub EnumFontsW
stub EnumICMProfilesA
stub EnumICMProfilesW
stub ExtCreatePen
stub ExtCreateRegion
stub ExtSelectClipRgn
stub ExtTextOutW
stub FillPath
stub FlattenPath
stub GdiComment
stub GdiGetBatchLimit
stub GdiSetBatchLimit
stub GetArcDirection
stub GetCharABCWidthsFloatA
stub GetCharABCWidthsFloatW
stub GetCharABCWidthsW
stub GetCharWidth32A
stub GetCharWidth32W
stub GetCharWidthFloatA
stub GetCharWidthFloatW
stub GetCharWidthW
stub GetCharacterPlacementA
stub GetCharacterPlacementW
stub GetClipRgn
stub GetColorAdjustment
stub GetColorSpace
stub GetCurrentObject
stub GetDIBColorTable
stub GetDeviceGammaRamp
stub GetEnhMetaFileA
stub GetEnhMetaFileBits
stub GetEnhMetaFileDescriptionA
stub GetEnhMetaFileDescriptionW
stub GetEnhMetaFileHeader
stub GetEnhMetaFilePaletteEntries
stub GetEnhMetaFileW
stub GetFontLanguageInfo
stub GetGlyphOutlineW
stub GetICMProfileA
stub GetICMProfileW
stub GetKerningPairsW
stub GetLogColorSpaceA
stub GetLogColorSpaceW
stub GetMetaFileW
stub GetMetaRgn
stub GetMiterLimit
stub GetObjectType
stub GetObjectW
stub GetOutlineTextMetricsW
stub GetPath
stub GetPixelFormat
stub GetRandomRgn
stub GetRegionData
stub GetTextCharset
stub GetTextCharsetInfo
stub GetTextExtentExPointA
stub GetTextExtentExPointW
stub GetTextExtentPoint32A
stub GetTextExtentPoint32W
stub GetTextExtentPointW
stub GetTextFaceW
stub GetTextMetricsW
stub GetWinMetaFileBits
stub GetWorldTransform
stub MaskBlt
stub ModifyWorldTransform
stub PathToRegion
stub PlayEnhMetaFile
stub PlayEnhMetaFileRecord
stub PlgBlt
stub PolyBezier
stub PolyBezierTo
stub PolyDraw
stub PolyPolyline
stub PolyTextOutA
stub PolyTextOutW
stub PolylineTo
stub RemoveFontResourceW
stub ResetDCW
stub SelectClipPath
stub SetArcDirection
stub SetColorAdjustment
stub SetColorSpace
stub SetDIBColorTable
stub SetDeviceGammaRamp
stub SetEnhMetaFileBits
stub SetICMMode
stub SetICMProfileA
stub SetICMProfileW
stub SetMetaRgn
stub SetMiterLimit
stub SetPixelFormat
stub SetPixelV
stub SetWinMetaFileBits
stub SetWorldTransform
stub StartDocW
stub StrokeAndFillPath
stub StrokePath
stub SwapBuffers
stub TextOutW
stub TranslateCharsetInfo
stub UpdateICMRegKeyA
stub UpdateICMRegKeyW
stub WidenPath
