#import "KomaAgent.hpp"
#include "chromafilm_metal.h"
#import "KomaAgentProtocol.hpp"
#import "KomaExport.hpp"
#import "CFLibraryStore.hpp"

#import "KomaOutput.hpp"
#import "KomaPhoto.hpp"
#import "KomaAgentMasks.hpp"
#import "KomaAgentSchema.hpp"
#include "../../../core/recipes/koma_catalog.hpp"

namespace KomaAgent {
static NSArray* annotateAndFilterTools(NSArray* rawTools, NSString* toolset, bool editor) {
    static NSSet* readOnlyTools = [NSSet setWithArray:@[
        @"koma_describe", @"koma_list_photos", @"koma_analyze", @"koma_preview",
        @"koma_cull", @"koma_cluster", @"koma_editor_state", @"koma_editor_photos",
        @"koma_editor_exif", @"koma_editor_preview"
    ]];
    static NSSet* idempotentTools = [NSSet setWithArray:@[
        @"koma_describe", @"koma_list_photos", @"koma_analyze", @"koma_preview",
        @"koma_cull", @"koma_cluster", @"koma_editor_state", @"koma_editor_photos",
        @"koma_editor_exif", @"koma_editor_preview", @"koma_editor_select",
        @"koma_editor_view", @"koma_editor_apply"
    ]];
    static NSSet* essentialHeadless = [NSSet setWithArray:@[
        @"koma_describe", @"koma_list_photos", @"koma_analyze",
        @"koma_auto_grade", @"koma_preview", @"koma_export"
    ]];
    static NSSet* essentialEditor = [NSSet setWithArray:@[
        @"koma_describe", @"koma_analyze",
        @"koma_editor_state", @"koma_editor_photos", @"koma_editor_select",
        @"koma_editor_preview", @"koma_editor_auto_grade", @"koma_editor_apply",
        @"koma_editor_mask", @"koma_editor_export"
    ]];
    static NSSet* catalogHeadless = [NSSet setWithArray:@[
        @"koma_describe", @"koma_list_photos", @"koma_cull",
        @"koma_cluster", @"koma_export_lut"
    ]];
    static NSSet* catalogEditor = [NSSet setWithArray:@[
        @"koma_describe", @"koma_editor_state", @"koma_editor_photos",
        @"koma_editor_exif", @"koma_editor_cull", @"koma_editor_cluster",
        @"koma_editor_meta", @"koma_editor_variant", @"koma_editor_presets",
        @"koma_editor_sync", @"koma_editor_batch_export", @"koma_editor_export_lut"
    ]];

    NSSet* allow = nil;
    if ([toolset isEqualToString:@"essential"] || [toolset isEqualToString:@"core"]) {
        allow = editor ? essentialEditor : essentialHeadless;
    } else if ([toolset isEqualToString:@"catalog"]) {
        allow = editor ? catalogEditor : catalogHeadless;
    }

    NSMutableArray* out = [NSMutableArray arrayWithCapacity:rawTools.count];
    for (NSDictionary* t in rawTools) {
        NSString* name = t[@"name"];
        if (allow && ![allow containsObject:name]) continue;
        NSMutableDictionary* mt = [t mutableCopy];
        BOOL ro = [readOnlyTools containsObject:name];
        BOOL idem = [idempotentTools containsObject:name];
        mt[@"annotations"] = @{
            @"title": name,
            @"readOnlyHint": @(ro),
            @"destructiveHint": @NO,
            @"idempotentHint": @(idem),
            @"openWorldHint": @NO
        };
        [out addObject:mt];
    }
    return out;
}

NSArray* makeTools(bool images, bool editor, NSString* toolset) {
    NSDictionary* unit=range(-1,1);
    NSMutableDictionary* grading=[@{@"exposureEv":range(-1.5,1.5), @"vignetteFeather":range(.15,1)} mutableCopy];
    for (NSString* key in @[@"contrast",@"highlights",@"shadows",@"whites",@"blacks",@"temp",@"tint",
         @"vibrance",@"saturation",@"texture",@"clarity",@"dehaze",@"balance",@"blending",
         @"vignetteAmount",@"vignetteMid",@"vignetteRound",@"mistWarmth"]) grading[key]=unit;
    for (NSString* key in @[@"sharpen",@"lumaNR",@"chromaNR",@"vignetteProtect",
         @"mistAmount",@"mistRadius",@"mistThreshold",@"flashAmount",@"flashFalloff"]) grading[key]=range(0,1);
    for (NSString* key in @[@"wheelShadows",@"wheelMidtones",@"wheelHighlights",@"wheelGlobal"])
        grading[key]=array(unit,3,3,@"[s*cos(h), s*sin(h), luminance], saturation s <= 1, hue h in radians.");
    for (NSString* key in @[@"hslHue",@"hslSat",@"hslLum"])
        grading[key]=array(unit,8,8,@"Red, orange, yellow, green, aqua, blue, purple, magenta. Hue ±1 = ±30 degrees.");
    for (NSString* key in @[@"curveLuma",@"curveLight",@"curveR",@"curveG",@"curveB"])
        grading[key]=array(array(range(0,1),2,2,@"[x,y]"),2,32,
            @"Increasing x from 0 to 1. curveLuma = RGB master, curveLight = OKLab lightness.");
    NSDictionary* boolean=@{@"type":@"boolean"};
    grading[@"enabled"]=boolean;
    grading[@"muted"]=array(choices(@[@"light",@"color",@"presence",@"curves",@"mixer",@"wheels",@"detail",@"vignette",@"atmosphere"],@"Muted group"),0,9,@"Disabled grading groups.");
    grading[@"masks"]=array(object(maskFields(),@[@"kind"]),0,12,@"Complete local layer stack. 16000 total points. Subject and sky computed locally.");
    grading[@"pointHue"]=range(-1,360);
    grading[@"pointSat"]=grading[@"pointLum"]=range(0,1);
    grading[@"pointRange"]=range(1,180);
    grading[@"pointSatRange"]=grading[@"pointLumRange"]=range(.01,1);
    grading[@"pointShift"]=grading[@"pointSaturation"]=grading[@"pointLight"]=unit;
    NSDictionary* normalized=range(0,1);
    NSDictionary* spot=object(@{@"x":normalized,@"y":normalized,@"sx":normalized,@"sy":normalized,
        @"radius":range(.001,.15),@"feather":normalized,@"opacity":normalized,
        @"mode":choices(@[@"heal",@"clone"],@"Heal matches local light. Clone samples the source unchanged.")},
        @[@"x",@"y",@"sx",@"sy",@"radius"]);
    NSDictionary* opticalProfile=object(@{
        @"source":@{@"type":@"string",@"description":@"Origin: embedded_dng | embedded_sony | custom_lcp | lensfun."},
        @"name":@{@"type":@"string"},
        @"cropScale":range(0.1,10),
        @"distModel":choices(@[@"none",@"ptlens",@"poly3",@"poly5",@"dng_warp",@"lut"],@"Precision radial/tangential distortion model."),
        @"distParams":array(@{@"type":@"number"},0,24,@"Model coefficients."),
        @"vigModel":choices(@[@"none",@"pa",@"dng_radial",@"lut"],@"Precision linear-light radial illumination model."),
        @"vigParams":array(@{@"type":@"number"},0,24,@"Model coefficients."),
        @"tcaModel":choices(@[@"none",@"poly3",@"linear",@"lut",@"dng_warp3"],@"Precision transverse chromatic aberration model."),
        @"tcaParams":array(@{@"type":@"number"},0,36,@"Model coefficients."),
        @"enableDistortion":boolean,
        @"enableVignette":boolean,
        @"enableCa":boolean,
        @"strength":range(0,1.5)
    });
    NSDictionary* corrections=object(@{
        @"turns":choices(@[@0,@1,@2,@3],@"Clockwise quarter turns. angle adds clockwise degrees."),
        @"angle":range(-45,45),@"vertical":range(-100,100),@"horizontal":range(-100,100),
        @"distortion":range(-100,100),
        @"lensVignette":@{@"type":@"number",@"minimum":@-100,@"maximum":@100,@"description":@"Optical lens illumination falloff correction in linear light before film development (+ brightens corners, - darkens corners)."},
        @"caRed":@{@"type":@"number",@"minimum":@-10,@"maximum":@10,@"description":@"Red radial sampling offset in parts per thousand relative to green."},
        @"caBlue":@{@"type":@"number",@"minimum":@-10,@"maximum":@10,@"description":@"Blue radial sampling offset in parts per thousand relative to green."},
        @"opticalProfile":opticalProfile,
        @"crop":array(normalized,4,4,@"[left,top,width,height] after rotation and correction. Min size 0.01. Use [0,0,1,1] with aspect=0 to reset."),
        @"aspect":@{@"type":@"number",@"minimum":@0,@"maximum":@20,@"description":@"Width divided by height, 0.05 to 20. Zero unlocks the ratio."},
        @"spots":array(spot,0,100,@"Replace all patches. Destination x,y and sample sx,sy in original image coordinates, top left origin. Radius is a fraction of the shorter side.")
    });
    NSDictionary* px=@{@"type":@"integer",@"minimum":@1,@"maximum":@32768};
    NSDictionary* options=object(@{
        @"colorSpace":choices(KomaOutput::spaces(),@"Render directly from the Rec.2020 working gamut into the target color space and embed its ICC profile."),
        @"jpegQuality":@{@"type":@"integer",@"minimum":@1,@"maximum":@100},
        @"longEdge":px,@"shortEdge":px,@"width":px,@"height":px,@"allowUpscale":boolean,
        @"keepMetadata":boolean,@"stripGPS":boolean,
        @"hdrGainMap":@{@"type":@"boolean",@"description":@"Embed an ISO 21496-1 / Apple HDR Gain Map (XDR optical highlight headroom) in HEIC or JPEG exports while keeping the SDR base image unchanged."},
        @"percent":@{@"type":@"integer",@"minimum":@1,@"maximum":@400}
    });
    NSDictionary* edit=object(@{
        @"corrections":corrections,
        @"recipeId":@{@"type":@"string",@"description":@"Omit for original. Use an exact profile ID from koma_describe for film."},
        @"rawGray":array(range(.012,.95),0,3,@"Optional 18% card in linear RGB before metering. Use 3 values, or [] for auto. RAW film only."),
        @"rawTemp":@{@"type":@"number",@"minimum":@0,@"maximum":@12000,@"description":@"Linear RAW white balance temperature in Kelvin (2000..12000, or 0 for camera As-Shot WB). Applied before film development."},
        @"rawTint":@{@"type":@"number",@"minimum":@-100,@"maximum":@100,@"description":@"Linear RAW green-magenta tint (-100..+100, 0 = camera WB). Applied before film development."},
        @"rawHighlightMode":choices(@[@0,@1,@2,@3],@"Linear RAW highlight recovery mode: 0 physical protect (default), 1 soft roll-off, 2 deep channel reconstruction, 3 raw clip."),
        @"userExposureEv":range(-2,2), @"pushStops":choices(@[@-1,@0,@1,@2],@"Film push/pull"),
        @"formatMm":choices(@[@18,@36,@56,@120],@"Film width in mm. Default 36."),
        @"enableGrain":boolean,
        @"grainAmount":@{@"type":@"number",@"minimum":@0,@"maximum":@2,@"description":@"Independent dye-cloud film grain strength multiplier (0 = grain-free, 1 = calibrated stock default, 2 = pronounced grain)."},
        @"halationAmount":@{@"type":@"number",@"minimum":@0,@"maximum":@2,@"description":@"Independent optical TIR halation & base scatter multiplier (0 = suppressed/remjet-restored, 1 = calibrated stock default, 2 = accentuated glow)."},
        @"jpegDisabled":boolean, @"userWarmth":unit, @"printExposureEv":unit,
        @"outputMode":choices(@[@0,@1,@2,@3],@"0 scan (default), 1 glossy, 2 pearl, 3 matte"),
        @"scannerHead":choices(@[@"stock",@"narrow",@"broad",@"portraScan1"],@"Only for color negative scan. portraScan1 requires a profile calibrated for that scanner."),
        @"grading":object(grading)
    });
    NSDictionary* input=@{@"type":@"string",@"description":@"One image filename in the configured input folder."};
    NSDictionary* output=@{@"type":@"string",@"description":@"New filename in the output folder. Collisions are numbered."};
    NSDictionary* fields=@{@"input":input, @"output":output, @"edit":edit};
    NSMutableDictionary* exportFields=[fields mutableCopy];
    exportFields[@"exportOptions"]=options;
    // Only the renderer consumes sample positions. Treat them like image data:
    // clients without image permission cannot use repeated calls as a pixel reader.
    NSDictionary* samples=array(object(@{@"x":normalized,@"y":normalized,@"radius":range(.001,.1)},@[@"x",@"y"]),1,maxColorSamples,
        @"Circles on the final preview, top-left origin, x/y 0..1. Radius is a fraction of the short side (default .02). Returns medianSRGB (0..255 before JPEG) and sourceXY for masks, in request order.");
    NSDictionary* visualMode=choices(@[@"current",@"compare",@"crop",@"scopes"],
        @"Real-time visual proof mode (Track B): current=rendered photo, compare=side-by-side ORIGINAL|GRADED, crop=1:1 detail ROI, scopes=rendered photo + RGB curve/parade/gamut HUD.");
    NSDictionary* roi=array(normalized,4,4,@"[x,y,w,h] top-left normalized crop box for visualMode='crop'. Default center [0.25,0.25,0.5,0.5].");
    NSDictionary* maxEdge=@{@"type":@"integer",@"minimum":@320,@"maximum":@2400,@"description":@"Optional visual proof max edge in pixels (320..2400)."};
    NSMutableDictionary* previewFields=[fields mutableCopy];
    previewFields[@"visualMode"]=visualMode;
    previewFields[@"roi"]=roi;
    previewFields[@"maxEdge"]=maxEdge;
    previewFields[@"includeDelta"]=boolean;
    if (images) previewFields[@"samples"]=samples;
    NSDictionary* analyzeFields=@{
        @"input":input,
        @"reference":@{@"type":@"string",@"description":@"Optional reference photo filename in the input folder. Returns quantitative tonal/color deltas, 3 closed-loop proposals, and (when images/output enabled) a side-by-side TARGET|REFERENCE visual proof."},
        @"edit":edit,
        @"output":output,
        @"visualMode":visualMode,
        @"roi":roi,
        @"maxEdge":maxEdge
    };
    NSString* preview=images ? @"Dual-Track inspection: return BOTH real-time visual proof JPEG (current/compare/crop/scopes) AND quantitative telemetry (toneCurve, rgbCurves, wide-gamut P3/sRGB, channelClipPct, sharpness, OkLab casts, anomalies)." : @"Return quantitative telemetry (toneCurve, rgbCurves, wide-gamut P3/sRGB, channelClipPct, sharpness, OkLab casts, anomalies). Inline images disabled.";
    NSArray* tools=@[
        @{@"name":@"koma_describe", @"description":@"List film profiles, API version, dual-track preview capabilities and permissions.",
          @"inputSchema":object(@{})},
        @{@"name":@"koma_list_photos", @"description":@"List up to 100 input image filenames. Continue with nextOffset if present.",
          @"inputSchema":object(@{@"offset":@{@"type":@"integer",@"minimum":@0,@"maximum":@2147483647}})},
        @{@"name":@"koma_analyze", @"description":@"Dual-Track photo diagnosis: returns Track A quantitative scopes (toneCurve, rgbCurves, rgbHistogram16, Display P3/sRGB gamut, per-channel clipping, OkLab zone casts, 8-sector OkLCH, skin & sharpness, anomalies) AND Track B live visual proof (TARGET|REFERENCE side-by-side when reference is provided, if images/output enabled). Provide optional reference to also get 3 closed-loop look proposals.",
          @"inputSchema":object(analyzeFields,@[@"input"])},
        @{@"name":@"koma_preview", @"description":[preview stringByAppendingString:
          @" Start from the original each call. Omit edit to inspect a reference in the input folder. Optional output saves a JPEG."],
          @"inputSchema":object(previewFields,@[@"input"])},
        @{@"name":@"koma_export", @"description":@"Stateless export from the original with the complete edit. IMPORTANT: ALWAYS pass the complete 'edit' object (e.g. from koma_auto_grade or koma_preview) — omitting 'edit' exports an UNGRADED original! JPEG/PNG, 10-bit HEIC, or 16-bit TIFF. Preserves EXIF by default (GPS stripped). Omit sizing for full resolution. Choose at most one of longEdge, shortEdge, percent or width/height (fit). Returns outputPath, appliedRecipe, usedDefaultEdit, final dimensions, bit depth and color space.",
          @"inputSchema":object(exportFields,@[@"input",@"output"])},
        @{@"name":@"koma_cull", @"description":@"Batch technical culling & ranking over up to 50 input photos: evaluates sharpness/focus, exposure balance, highlight/shadow/channel clipping, dynamic range and portrait skin, returning sorted overallScore (0-100), recommendedRating (1-5) and anomaly flags.",
          @"inputSchema":object(@{
              @"inputs":array(input,1,50,@"Optional list of up to 50 input filenames. Omit to cull the first 50 photos in the input folder.")
          })},
        @{@"name":@"koma_auto_grade", @"description":@"Proactive closed-loop baseline auto-grading: diagnoses tonal/clipping/color-cast anomalies and runs up to 3 damped GPU Metal render-verify-converge rounds toward a target style intent (natural, editorial_film, airy_jp, cinematic_night, vivid_slide, silver_bw), returning the converged edit, before/after telemetry, and optional BEFORE|AFTER visual proof.",
          @"inputSchema":object(@{
              @"input":input,
              @"intent":choices(@[@"natural",@"editorial_film",@"airy_jp",@"cinematic_night",@"vivid_slide",@"silver_bw"],@"Target grading intent. Defaults to editorial_film."),
              @"recipeId":@{@"type":@"string",@"description":@"Optional explicit film profile ID to constrain the auto-grade."},
              @"output":output,
              @"visualMode":visualMode,
              @"maxEdge":maxEdge
          },@[@"input"])},
        @{@"name":@"koma_cluster", @"description":@"On-device Apple Vision burst similarity clustering & best-pick selector over up to 60 input photos: computes offline VNFeaturePrint perceptual distances to group burst/near-duplicate shots into stacks and picks the sharpest, best-exposed hero frame in each cluster.",
          @"inputSchema":object(@{
              @"inputs":array(input,1,60,@"Optional list of up to 60 input filenames. Omit to cluster the first 60 photos in the input folder."),
              @"distanceThreshold":range(0.05,1.8)
          })},
        @{@"name":@"koma_export_lut", @"description":@"Bake a Koma physical film darkroom + global grading recipe into a standards-compliant Adobe 3D .cube LUT (17^3, 33^3, or 65^3) for DaVinci Resolve, Final Cut Pro, or real-time camera LUTs.",
          @"inputSchema":object(@{
              @"output":@{@"type":@"string",@"description":@"New .cube filename in the output folder. Collisions are numbered."},
              @"edit":edit,
              @"size":choices(@[@17,@33,@65],@"3D LUT grid size (default 33)."),
              @"colorSpace":choices(@[@"sRGB",@"displayP3"],@"Target color space (default sRGB)."),
              @"title":@{@"type":@"string",@"maxLength":@64,@"description":@"Optional LUT title header."}
          },@[@"output"])}
    ];
    if (!editor) return annotateAndFilterTools(tools, toolset, false);
    NSMutableDictionary* patch=[edit[@"properties"] mutableCopy];
    patch[@"recipeId"]=@{@"type":@"string",@"description":@"Exact profile ID. Enables film. Omit to keep current film."};
    patch[@"filmDisabled"]=boolean;
    // Preview and Apply share the same patch, except for post-render framing.
    NSDictionary* trial=object([patch copy]);
    patch[@"dateBack"]=boolean;
    patch[@"dateStyle"]=choices(@[@0,@1,@2],@"Date layout.");
    patch[@"dateText"]=@{@"type":@"string",@"maxLength":@32};
    NSArray* labels=@[@"camera",@"lens",@"focal",@"aperture",@"shutter",@"iso",@"date",@"recipe",@"signature"];
    NSMutableDictionary* values=[NSMutableDictionary dictionary];
    for (NSString* key in labels) values[key]=@{@"type":@"string",@"maxLength":@80};
    patch[@"mount"]=object(@{
        @"style":choices(@[@"none",@"gallery",@"blur",@"gear",@"palette",@"instant",@"film"],@"Frame style"),
        @"mode":choices(@[@"off",@"compact",@"full",@"custom"],@"Metadata mode"),
        @"font":choices(@[@"auto",@"sans",@"serif",@"mono",@"script"],@"Typeface"),
        @"align":choices(@[@"auto",@"left",@"center",@"right"],@"Alignment"),
        @"ratio":choices(@[@"auto",@"original",@"1:1",@"3:4",@"4:5",@"9:16"],@"Canvas aspect"),
        @"width":range(0,30),@"radius":range(0,12),@"shadow":range(0,90),@"blur":range(1,12),@"size":range(65,155),
        @"color":@{@"type":@"string",@"maxLength":@7,@"description":@"#RRGGBB"},
        @"fields":array(choices(labels,@"Metadata field"),0,9,@"Visible fields"), @"values":object(values)
    });
    NSDictionary* rev=@{@"type":@"string",@"description":@"Latest revision from koma_editor_state. Read again after conflicts."};
    NSMutableDictionary* livePreview=[@{@"revision":rev,@"output":output,@"edit":trial,@"resetGrading":boolean,
        @"visualMode":visualMode,@"roi":roi,@"maxEdge":maxEdge,@"includeDelta":boolean} mutableCopy];
    if (images) livePreview[@"samples"]=samples;
    NSDictionary* index=@{@"type":@"integer",@"minimum":@0,@"maximum":@11};
    NSMutableDictionary* changes=[maskFields() mutableCopy];
    [changes removeObjectForKey:@"kind"];
    NSArray* allTools = [tools arrayByAddingObjectsFromArray:@[
        @{@"name":@"koma_editor_state",@"description":@"Read active photo, edit, masks, revision, undo/redo status, plus any pendingProposal awaiting user review and lastProposalDecision (accepted/saved_as_variant/rejected).",
          @"inputSchema":object(@{})},
        @{@"name":@"koma_editor_photos",@"description":@"List up to 100 photos in the current editor filter.",
          @"inputSchema":tools[1][@"inputSchema"]},
        @{@"name":@"koma_editor_select",@"description":@"Open a listed photo by ID. Poll state until loaded.",
          @"inputSchema":object(@{@"photoId":@{@"type":@"string"},@"revision":rev},@[@"photoId",@"revision"])},
        @{@"name":@"koma_editor_apply",@"description":@"Apply or propose an edit patch in the editor window. Prefer mode='propose' (with optional proposalTitle & proposalSummary) to stage the look in Koma's native AI Proposal Review Bar with live A/B split compare so the user can click Accept, Save as Copy, or Reject before saving. Use mode='commit' (default) to save directly in one undo step when explicitly requested. Omitted controls stay unchanged. masks replaces all layers. resetGrading resets grading including masks before patching.",
          @"inputSchema":object(@{
            @"revision":rev,
            @"edit":object(patch),
            @"resetGrading":boolean,
            @"mode":choices(@[@"commit",@"propose"],@"commit saves directly (default); propose stages in Koma's native AI Proposal Review Bar with live Before/After split compare for user approval."),
            @"proposalTitle":@{@"type":@"string",@"maxLength":@64,@"description":@"Short title shown in Koma's AI Proposal Bar when mode='propose'."},
            @"proposalSummary":@{@"type":@"string",@"maxLength":@200,@"description":@"Concise rationale shown in Koma's AI Proposal Bar when mode='propose'."}
          },@[@"revision",@"edit"])},
        @{@"name":@"koma_editor_mask",@"description":@"Add one mask (mask), update (index + changes), remove (index), or reorder (index + to). Zero-based. Updating preserves AI segmentation.",
          @"inputSchema":object(@{@"revision":rev,@"action":choices(@[@"add",@"update",@"remove",@"move"],@"Layer operation"),
            @"mask":object(maskFields(),@[@"kind"]),@"changes":object(changes),@"index":index,@"to":index},@[@"revision",@"action"])},
        @{@"name":@"koma_editor_view",@"description":@"Show a panel, mask overlay or split comparison in the current window without editing pixels. Use panel=local with a layer index to inspect a mask.",
          @"inputSchema":object(@{@"revision":rev,@"panel":choices(@[@"film",@"global",@"local",@"presets",@"mount",@"crop",@"optics",@"repair"],@"Inspector"),
            @"index":index,@"overlay":boolean,@"compare":boolean,@"split":range(.02,.98)},@[@"revision"])},
        @{@"name":@"koma_editor_history",@"description":@"Undo or redo one edit in the current window.",
          @"inputSchema":object(@{@"revision":rev,@"action":choices(@[@"undo",@"redo"],@"Direction")},@[@"revision",@"action"])},
        @{@"name":@"koma_editor_preview",@"description":[preview stringByAppendingString:@" Render the current photo before framing. Optional edit tries a patch without saving or changing history. Each trial starts from the same revision. Omit masks to keep existing layers. Optional output saves a JPEG."],
          @"inputSchema":object(livePreview,@[@"revision"])},
        @{@"name":@"koma_editor_export",@"description":@"Export the saved edit including frame, never a preview trial. JPEG/PNG, 10-bit HEIC, or 16-bit TIFF. Preserves EXIF by default (GPS stripped). Omit sizing for full resolution. Returns final dimensions, bit depth and color space.",
          @"inputSchema":object(@{@"revision":rev,@"output":output,@"exportOptions":options},@[@"revision",@"output"])},
        @{@"name":@"koma_editor_presets",@"description":@"List built-in curated looks & user presets, apply one (with optional strength 0.2..1.0) in one undo step, save the active photo's look as a named user preset, or delete a user preset.",
          @"inputSchema":object(@{
            @"revision":rev,
            @"action":choices(@[@"list",@"apply",@"save",@"delete"],@"Preset library operation"),
            @"name":@{@"type":@"string",@"maxLength":@40,@"description":@"Preset name (or curated look id/name for apply)."},
            @"strength":range(.2,1),
            @"includeFilm":boolean,@"includeMasks":boolean,@"includeMount":boolean,
            @"includeArchived":boolean,@"overwrite":boolean
          },@[@"revision",@"action"])},
        @{@"name":@"koma_editor_sync",@"description":@"Batch-sync the active photo's film, grading, and/or mount recipe onto up to 100 online library photos in one atomic save while preserving each target photo's crop, straightening, repairs and RAW 18% gray card.",
          @"inputSchema":object(@{
            @"revision":rev,
            @"photoIds":array(@{@"type":@"string"},1,100,@"Target online photo IDs from koma_editor_photos."),
            @"includeFilm":boolean,@"includeGrading":boolean,@"includeMasks":boolean,@"includeMount":boolean
          },@[@"revision",@"photoIds"])},
        @{@"name":@"koma_editor_meta",@"description":@"Manage library metadata and albums: update star ratings (0-5), color tags (0-7), favorites on up to 100 photos, or list/create/add/remove albums.",
          @"inputSchema":object(@{
            @"revision":rev,
            @"action":choices(@[@"update",@"listAlbums",@"createAlbum",@"addToAlbum",@"removeFromAlbum"],@"Catalog metadata or album operation."),
            @"photoIds":array(@{@"type":@"string"},1,100,@"Target photo IDs from koma_editor_photos."),
            @"rating":@{@"type":@"integer",@"minimum":@0,@"maximum":@5},
            @"colorTag":@{@"type":@"integer",@"minimum":@0,@"maximum":@7},
            @"favorite":boolean,
            @"albumName":@{@"type":@"string",@"maxLength":@64},
            @"albumId":@{@"type":@"string",@"maxLength":@64}
          },@[@"revision",@"action"])},
        @{@"name":@"koma_editor_exif",@"description":@"Read full shooting metadata (EXIF/TIFF camera, lens, focal length, aperture, shutter, ISO, capture date, RAW flag, dimensions) plus KomaLensDB auto-matched optical profile & recommended distortion/vignette corrections.",
          @"inputSchema":object(@{
            @"revision":rev,
            @"photoId":@{@"type":@"string",@"description":@"Optional photo ID from koma_editor_photos; defaults to the active photo."}
          },@[@"revision"])},
        @{@"name":@"koma_editor_variant",@"description":@"Manage non-destructive Virtual Copies (Variants) on the active photo: list, create (with optional edit patch), select, rename, delete, or trigger live A/B split compare between two looks.",
          @"inputSchema":object(@{
            @"revision":rev,
            @"action":choices(@[@"list",@"create",@"select",@"rename",@"delete",@"compare",@"clearCompare"],@"Virtual copy operation."),
            @"variantId":@{@"type":@"string",@"maxLength":@64},
            @"name":@{@"type":@"string",@"maxLength":@48},
            @"edit":object(patch)
          },@[@"revision",@"action"])},
        @{@"name":@"koma_editor_batch_export",@"description":@"Batch-export up to 100 online library photos in full resolution (JPG, PNG, 10-bit HEIC, or 16-bit TIFF with EXIF preservation) using each photo's saved edit and mount. Set includeAllVariants=true (or pass variantIds) to export multiple virtual copies of the same photo with automatic _<variantName> naming.",
          @"inputSchema":object(@{
            @"revision":rev,
            @"photoIds":array(@{@"type":@"string"},1,100,@"Target online photo IDs from koma_editor_photos."),
            @"format":choices(@[@"jpg",@"png",@"tiff16",@"heic"],@"Output file format. Defaults to jpg."),
            @"prefix":@{@"type":@"string",@"maxLength":@32},
            @"suffix":@{@"type":@"string",@"maxLength":@32},
            @"includeAllVariants":boolean,
            @"variantIds":array(@{@"type":@"string"},1,100,@"Optional specific virtual copy IDs to export."),
            @"exportOptions":options
          },@[@"revision",@"photoIds"])},
        @{@"name":@"koma_editor_cull",@"description":@"AI culling & quality ranking over up to 50 online library photos: scores sharpness/focus, exposure, clipping and dynamic range, optionally auto-applying recommended star ratings/favorites to the library.",
          @"inputSchema":object(@{
            @"revision":rev,
            @"photoIds":array(@{@"type":@"string"},1,50,@"Target online photo IDs from koma_editor_photos."),
            @"applyRatings":boolean,
            @"minStarToFavorite":@{@"type":@"integer",@"minimum":@1,@"maximum":@5}
          },@[@"revision",@"photoIds"])},
        @{@"name":@"koma_editor_auto_grade",@"description":@"Closed-loop baseline auto-grading on the active window photo (use when the user asks AI to suggest or auto-correct): runs up to 3 damped GPU Metal render-verify-converge rounds toward a target style intent. Set propose=true to stage the result in Koma's native AI Proposal Bar with live A/B split compare for user approval; otherwise commits when apply!=false.",
          @"inputSchema":object(@{
            @"revision":rev,
            @"intent":choices(@[@"natural",@"editorial_film",@"airy_jp",@"cinematic_night",@"vivid_slide",@"silver_bw"],@"Target grading intent. Defaults to editorial_film."),
            @"recipeId":@{@"type":@"string",@"description":@"Optional explicit film profile ID to constrain the auto-grade."},
            @"apply":boolean,
            @"propose":boolean,
            @"output":output,
            @"visualMode":visualMode,
            @"maxEdge":maxEdge
          },@[@"revision"])},
        @{@"name":@"koma_editor_cluster",@"description":@"On-device Apple Vision burst similarity clustering & best-pick selector over up to 60 online library photos: groups visually similar burst stacks, picks the sharpest hero frame per stack, and optionally auto-rates/favorites all best picks in the catalog.",
          @"inputSchema":object(@{
            @"revision":rev,
            @"photoIds":array(@{@"type":@"string"},1,60,@"Target online photo IDs from koma_editor_photos."),
            @"distanceThreshold":range(0.05,1.8),
            @"applyBestPickRatings":boolean,
            @"bestPickRating":@{@"type":@"integer",@"minimum":@1,@"maximum":@5},
            @"favoriteBestPicks":boolean
          },@[@"revision",@"photoIds"])},
        @{@"name":@"koma_editor_export_lut",@"description":@"Bake the active window photo's current physical film + global grading look into a standards-compliant Adobe 3D .cube LUT (17^3, 33^3, or 65^3) in the output folder.",
          @"inputSchema":object(@{
            @"revision":rev,
            @"output":@{@"type":@"string",@"description":@"New .cube filename in the output folder. Collisions are numbered."},
            @"size":choices(@[@17,@33,@65],@"3D LUT grid size (default 33)."),
            @"colorSpace":choices(@[@"sRGB",@"displayP3"],@"Target color space (default sRGB)."),
            @"title":@{@"type":@"string",@"maxLength":@64,@"description":@"Optional LUT title header."}
          },@[@"revision",@"output"])}
    ]];
    return annotateAndFilterTools(allTools, toolset, true);
}

NSString* validate(id value, NSDictionary* schema, NSString* path) {
    NSString* type=schema[@"type"];
    NSString* mismatch=[NSString stringWithFormat:@"%@ must be %@",path,type];
    if ([type isEqual:@"object"]) {
        if (![value isKindOfClass:NSDictionary.class]) return mismatch;
        for (NSString* key in schema[@"required"])
            if (!value[key]) return [NSString stringWithFormat:@"%@.%@ is required",path,key];
        for (NSString* key in value) {
            NSDictionary* field=schema[@"properties"][key];
            NSString* sub=[path stringByAppendingFormat:@".%@",key];
            if (!field) return [sub stringByAppendingString:@" is not supported"];
            NSString* error=validate(value[key],field,sub);
            if (error) return error;
        }
    } else if ([type isEqual:@"array"]) {
        if (![value isKindOfClass:NSArray.class] || [value count]<[schema[@"minItems"] unsignedIntegerValue] ||
            [value count]>[schema[@"maxItems"] unsignedIntegerValue])
            return [NSString stringWithFormat:@"%@ needs %@ to %@ entries",path,schema[@"minItems"],schema[@"maxItems"]];
        for (NSUInteger i=0;i<[value count];i++) {
            NSString* error=validate(value[i],schema[@"items"],[path stringByAppendingFormat:@"[%lu]",(unsigned long)i]);
            if (error) return error;
        }
    } else if ([type isEqual:@"string"]) {
        if (![value isKindOfClass:NSString.class]) return mismatch;
        if (schema[@"maxLength"] && [value length]>[schema[@"maxLength"] unsignedIntegerValue])
            return [path stringByAppendingString:@" is too long"];
    } else if ([type isEqual:@"boolean"]) {
        if (CFGetTypeID((__bridge CFTypeRef)value)!=CFBooleanGetTypeID()) return mismatch;
    } else {
        if (!number(value)) return mismatch;
        double v=[value doubleValue];
        if ([type isEqual:@"integer"] && std::floor(v)!=v) return mismatch;
        if (schema[@"minimum"] && (v<[schema[@"minimum"] doubleValue] || v>[schema[@"maximum"] doubleValue]))
            return [NSString stringWithFormat:@"%@ must be in [%@, %@]",path,schema[@"minimum"],schema[@"maximum"]];
    }
    if (schema[@"enum"] && ![schema[@"enum"] containsObject:value])
        return [path stringByAppendingString:@" is not an allowed value"];
    return nil;
}

NSString* validateEdit(NSDictionary* edit, NSDictionary* profile, bool patch) {
    if (edit[@"recipeId"] && !profile) return @"Unknown recipeId. See koma_describe.";
    if (!KomaPhoto::valid(edit[@"corrections"])) return @"Invalid crop, aspect ratio or repair spot.";
    if (!patch && !profile && edit.count>(edit[@"grading"] ? 1u : 0u)+(edit[@"corrections"] ? 1u : 0u)) return @"Film settings require recipeId.";
    if ([edit[@"rawGray"] count] && [edit[@"rawGray"] count]!=3) return @"Expected three linear RAW card values or [].";
    NSString* head=edit[@"scannerHead"];
    if (!patch && head && ![head isEqual:@"stock"]) {
        if ([edit[@"outputMode"] intValue] || ![profile[@"colorScan"] boolValue])
            return @"Choose a color negative scan for scannerHead.";
        if ([head isEqual:@"portraScan1"]) {
            const auto profileId = koma::recipes::profile_for([profile[@"baseRecipeId"] UTF8String] ?: "",
                                                       [profile[@"stockCalibration"] UTF8String] ?: "original", CF_RENDER_VERSION);
            if (!koma::recipes::tuning_for(profileId).portraScan)
                return @"The chosen profile does not support portraScan1.";
        }
    }
    NSString* color=edit[@"mount"][@"color"];
    if (color && (color.length!=7 || ![color hasPrefix:@"#"] ||
        [[color substringFromIndex:1] rangeOfCharacterFromSet:[NSCharacterSet characterSetWithCharactersInString:@"0123456789abcdefABCDEF"].invertedSet].location!=NSNotFound))
        return @"Expected mount.color in #RRGGBB format.";
    for (NSString* key in edit[@"grading"]) {
        NSArray* values=edit[@"grading"][key];
        if ([key hasPrefix:@"curve"]) {
            if ([values.firstObject[0] doubleValue]!=0 || [values.lastObject[0] doubleValue]!=1)
                return [key stringByAppendingString:@" must start at x=0 and end at x=1"];
            double last=-1;
            for (NSArray* point in values) {
                double x=[point[0] doubleValue];
                if (x-last<0.0001) return [key stringByAppendingString:@" needs increasing x coordinates"];
                last=x;
            }
        }
        if ([key hasPrefix:@"wheel"] && std::hypot([values[0] doubleValue],[values[1] doubleValue])>1.000001)
            return [key stringByAppendingString:@" saturation exceeds 1"];
    }
    return nil;
}

bool filename(NSString* name) {
    return name.length && ![name hasPrefix:@"."] && ![name containsString:@"/"] &&
        ![name containsString:@":"] && ![name containsString:@"\\"] &&
        [name rangeOfCharacterFromSet:NSCharacterSet.controlCharacterSet].location==NSNotFound &&
        [name lengthOfBytesUsingEncoding:NSUTF8StringEncoding]<=255;
}

bool photo(NSURL* folder, NSString* name) {
    if (!filename(name) || ![cf_supported_extensions() containsObject:name.pathExtension.lowercaseString]) return false;
    struct stat file{};
    NSURL* url=[folder URLByAppendingPathComponent:name isDirectory:NO];
    return !lstat(url.fileSystemRepresentation,&file) && S_ISREG(file.st_mode);
}

NSDictionary* photos(NSURL* folder, NSUInteger offset) {
    NSArray* files=[NSFileManager.defaultManager contentsOfDirectoryAtPath:folder.path error:nil];
    if (!files) return failure(@"input_unavailable",@"Cannot read input folder.");
    NSMutableArray* names=[NSMutableArray array];
    NSUInteger seen=0;
    for (NSString* name in [files sortedArrayUsingSelector:@selector(compare:)]) {
        if (!photo(folder,name) || seen++<offset) continue;
        if (names.count==100) return @{@"ok":@YES,@"photos":names,@"nextOffset":@(offset+100)};
        [names addObject:name];
    }
    return @{@"ok":@YES,@"photos":names};
}
} // namespace KomaAgent
