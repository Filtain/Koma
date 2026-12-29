// Koma Bilingual Internationalization (zh-CN / en)
// Zero-dependency live translator with exact original-text preservation and dynamic DOM observation.
(() => {
  const ZH_TO_EN = {
    "按画面相似度分组，根据清晰度和曝光推荐照片": "Group similar photos and suggest picks by sharpness and exposure",
    // Brand & Top Toolbar
    "Koma — 物理胶片暗房": "Koma — Physical Film Darkroom",
    "物理胶片暗房": "Physical Film Darkroom",
    "目录": "Library",
    "网格": "Grid",
    "灯箱": "Light Table",
    "批量导入": "Import",
    "导入": "Import",
    "对比": "Compare",
    "装裱": "Mount",
    "适应": "Fit",
    "导出成片": "Export",
    "已导出 ✓": "Exported ✓",
    "导出中…": "Exporting…",
    "就绪": "Ready",
    "Apple M3 Metal 3 就绪": "Apple M3 Metal 3 Ready",
    "展开/收起图库目录 (L)": "Toggle Library Sidebar (L)",
    "切换图库网格与暗房视图 (G)": "Toggle Grid / Darkroom View (G)",
    "真实物理毫米尺寸灯箱看片台 (T)": "Physical mm-Scale Light Table (T)",
    "批量导入照片或整个文件夹 (⌘I)": "Import Photos or Folders (⌘I)",
    "分屏原图对比 (按住 Space 临时看原图)": "Split Compare (Hold Space for Original)",
    "添加默认边框并打开照片装裱": "Add Frame & Open Photo Mount",
    "画布缩放 (Z 切换 100% / 适应 · ⌘+/- · 双指捏合)": "Canvas Zoom (Z Fit/100% · ⌘+/- · Pinch)",
    "缩小": "Zoom Out",
    "缩小 (⌘-)": "Zoom Out (⌘-)",
    "放大": "Zoom In",
    "放大 (⌘+)": "Zoom In (⌘+)",
    "点击切换 适应 / 100% (Z · ⌘0 复位)": "Click to Toggle Fit / 100% (Z · ⌘0 Reset)",
    "预览色域": "Preview Gamut",
    "切换中英文界面": "Switch Language (中文 / English)",

    // Library Sidebar & Filters
    "搜索文件名 / 相机型号…": "Search filename / camera…",
    "主图库": "Main Catalog",
    "导入旧图库": "Import Old",
    "从旧版 library.sqlite 创建独立副本": "Create standalone copy from legacy library.sqlite",
    "挂载 LR/C1": "Mount LR/C1",
    "只读挂载 Lightroom Classic (.lrcat) 或 Capture One 目录": "Read-only mount Lightroom Classic (.lrcat) or Capture One catalog",
    "切换图库": "Switch",
    "全部照片": "All Photos",
    "最近导入": "Recent Imports",
    "已收藏": "Favorites",
    "离线原片": "Offline",
    "查找": "Scan",
    "已调色": "Edited",
    "快速筛选 · Filter": "Quick Filter",
    "文件格式": "File Format",
    "全部": "All",
    "全": "All",
    "全部色标": "All Color Tags",
    "红": "Red", "橙": "Orange", "黄": "Yellow", "绿": "Green", "青": "Cyan", "蓝": "Blue", "紫": "Purple",
    "我的相册 · Albums": "Albums",
    "新建相册": "New Album",
    "输入相册名称后回车…": "Album name, press Enter…",
    "已导入文件夹 · Folders": "Folders",
    "复制配方": "Copy Recipe",
    "复制当前照片的胶卷与色彩参数": "Copy current film & color recipe",
    "粘贴配方": "Paste Recipe",
    "将已复制配方粘贴到选中的照片": "Paste copied recipe to selected photos",
    "批量导出": "Batch Export",
    "批量导出选中/当前列表照片": "Batch export selected or listed photos",
    "移出目录": "Remove",
    "从目录移出记录（不删磁盘原图）": "Remove from catalog (keeps original files on disk)",
    "删除相册": "Delete Album",
    "重新定位原片": "Relink Original",

    // Dropzone & Stage
    "拖入照片或整个文件夹，进入物理胶片暗房": "Drop Photos or Folders into the Physical Film Darkroom",
    "支持单张或批量导入 RAW / JPG 文件夹建立 App 内目录，非破坏性管理每张成片。": "Import single shots or entire RAW / JPG folders into a non-destructive catalog.",
    "全链路 81 波段光学与化学显影 + 实时 GPU 直方图与色彩微调。": "81-band spectral optical & chemical development with real-time GPU scopes & grading.",
    "支持整文件夹递归导入": "Recursive Folder Import",
    "松开以批量导入照片 / 文件夹至物理胶片暗房": "Release to Import Photos / Folders into Koma",
    "数码原图": "Original",
    "对照方案": "Compare Variant",
    "原片": "Original",

    // Grid & Light Table
    "按导入时间": "Date Imported",
    "按拍摄时间": "Date Captured",
    "按文件名": "Filename",
    "按星级": "Rating",
    "全选": "Select All",
    "半格双联": "Half-Frame Diptych",
    "选中 2 张照片拼合为半格双联胶片": "Compose 2 selected photos into a Half-Frame Diptych",
    "加入相册": "Add to Album",
    "粘贴装裱": "Paste Mount",
    "暗房灯箱 · 物理毫米比例": "Darkroom Light Table · Physical mm Scale",
    "18mm 半格 / 135 / 120 / 4×5 真实画幅比例 · 拖拽自由排片": "True 18mm / 135 / 120 / 4×5 mm proportions · Drag to arrange",
    "灯箱背光色温": "Light Table Backlight",
    "5000K 标准灯": "5000K Daylight",
    "3200K 暖灯": "3200K Tungsten",
    "暗房印相纸": "Darkroom Proof",
    "比例": "Scale",
    "灯箱放大倍率": "Light Table Zoom",
    "自动排片": "Auto Layout",
    "按物理毫米比例自动整齐排片": "Auto-arrange frames by true physical mm scale",
    "将选中的 2 张照片制作半格双联": "Create Half-Frame Diptych from 2 selected photos",
    "导出印相表": "Export Contact Sheet",
    "导出高清物理比例接触印相表": "Export high-resolution physical-scale contact sheet",

    // Right Inspector Header, Histogram & Variants
    "暗部截断比例": "Shadow Clipping",
    "高光截断比例": "Highlight Clipping",
    "撤销当前照片的调整 ⌘Z": "Undo Edit (⌘Z)",
    "撤销调整": "Undo",
    "重做当前照片的调整 ⇧⌘Z": "Redo Edit (⇧⌘Z)",
    "重做调整": "Redo",
    "RGB · 直方图": "RGB · Histogram",
    "黑": "Blk", "阴影": "Shd", "中间调": "Mid", "高光": "Hi", "白": "Wht",
    "方案副本": "Virtual Copies",
    "A/B 对比": "A/B Split",
    "退出 A/B": "Exit A/B",
    "颗粒强度": "Grain Strength",
    "光学光晕": "Optical Halation",
    "Apple XDR / EDR 高动态高光预览（保留纸白肤色，高光突破 SDR 上限）": "Apple XDR / EDR High-Dynamic-Range Highlight Preview (paper-white skin, XDR specular headroom)",
    "全部机身": "All Cameras",
    "全部镜头": "All Lenses",
    "全部 ISO": "All ISO",
    "按机身筛选": "Filter by Camera",
    "按镜头筛选": "Filter by Lens",
    "按 ISO 筛选": "Filter by ISO",
    "同步对比": "Sync Compare",
    "连拍聚类": "Burst Cluster",
    "AI 闭环定调": "AI Auto-Grade",
    "编辑部胶片": "Editorial Film",
    "自然还原基线": "Natural Baseline",
    "日系空气清透": "Airy Japanese",
    "电影暗夜霓虹": "Cinematic Night",
    "浓郁反转灯箱": "Vivid Slide",
    "经典银盐黑白": "Silver B&W",
    "导出 LUT": "Export LUT",
    "复位": "Reset",
    "多图同步对比 · 2-Up / 4-Up 选片台": "Synced Multi-Photo Compare · 2-Up / 4-Up",
    "滚轮/双击同步缩放至 400% · 拖拽同步平移核对对焦与锐度 · 一键星标收藏": "Wheel / double-click to sync-zoom up to 400% · Drag to inspect focus & sharpness",
    "标记全部最佳": "Rate All Best Picks",
    "进入暗房": "Open in Darkroom",
    "视图：原片核焦": "View: Focus Check",
    "视图：已调成片": "View: Graded",
    "切换原片核焦或已调成片对比": "Toggle between original focus check and graded look",
    "清空全部筛选": "Clear All Filters",
    "拖动左边界调整宽度 · 双击复位默认尺寸": "Drag left edge to resize width · Double-click to reset",
    "拖动下边界调整高度 · 双击复位默认尺寸": "Drag bottom edge to resize height · Double-click to reset",
    "拖动左下角同时调整宽高 · 双击复位默认尺寸": "Drag bottom-left corner to resize width & height · Double-click to reset",
    "已复位右侧面板默认尺寸": "Reset inspector panel size",
    "导出全部": "Export All",
    "导出此照片的全部虚拟副本": "Export all virtual copies of this photo",
    "与另一方案进行 A/B 分屏对比": "Live A/B split compare against another copy",
    "+ 新建副本": "+ New Copy",
    "基于当前参数创建独立虚拟副本（不复制原片）": "Create independent virtual copy (no file duplication)",
    "单击切换方案 · 双击重命名": "Click to switch · Double-click to rename",
    "删除此虚拟副本": "Delete virtual copy",
    "胶片模拟": "Film Emulation",
    "关闭胶片模拟，直接在原片上调色": "Bypass film stock and grade original photo directly",
    "物理暗房": "Darkroom",
    "色彩微调": "Grading",
    "修整": "Geometry",
    "裁剪、镜头校正与污点修复 (C)": "Crop, Optics & Spot Repair (C)",
    "照片装裱": "Mount",

    // Film Darkroom Tab (Layer 1)
    "RAW 线性解码 · 显影前": "RAW Linear Input · Pre-Develop",
    "恢复原机": "As Shot",
    "恢复相机原机白平衡与默认高光保护": "Restore camera As-Shot WB & default highlight protect",
    "线性色温 · Kelvin": "Linear Temp · Kelvin",
    "原机 WB": "As-Shot WB",
    "线性色调 · Tint": "Linear Tint",
    "高光重建 · Highlight": "Highlight Recovery",
    "物理保护": "Protect",
    "保护": "Protect",
    "柔和": "Soft",
    "重建": "Reconstruct",
    "原光": "Raw Clip",
    "保留原光": "Raw Clip",
    "柔和滚降": "Soft Roll-off",
    "深度重建": "Deep Reconstruct",
    "默认物理日光高光保护": "Default physical daylight highlight protection",
    "柔和肩部压缩与高光去溢色": "Soft shoulder roll-off & chroma desaturation",
    "多通道比例高光深度重建": "Multi-channel ratio highlight reconstruction",
    "关闭高光压缩保留原始反差": "Disable highlight compression (raw contrast)",
    "原片调色": "Direct Original Grading",
    "已跳过胶片、颗粒和相纸。打开胶片模拟即可恢复之前的暗房设置。": "Film stock, grain, and paper bypassed. Enable Film Emulation to restore.",
    "进入色彩微调": "Open Color Grading",
    "冲印出口": "Output Medium",
    "旧版 · 升级": "Legacy · Upgrade",
    "保留当前滑杆设置，切换并保存新版渲染": "Keep current sliders and upgrade to the latest renderer",
    "JPG 优化": "JPG Adapt",
    "优化 · 开": "JPG Adapt · On",
    "优化 · 关": "JPG Adapt · Off",
    "优化 · 升级": "JPG Adapt · Upgrade",
    "JPG 优化 · 升级": "JPG Adapt · Upgrade",
    "缓存实时": "Live Cache",
    "扫描风格": "Scanner Head",
    "81 波段 · 模拟": "81-Band · Spectral",
    "随胶卷": "Stock",
    "窄带": "Narrow",
    "宽带": "Broad",
    "实拍仿色": "Portra Match",
    "负片扫描": "Film Scan",
    "黑白扫描": "B&W Scan",
    "反转观片": "Slide Lightbox",
    "银盐光面": "RA-4 Glossy",
    "银盐绒面": "RA-4 Pearl",
    "银盐哑光": "Baryta Matte",
    "光面": "Glossy",
    "绒面": "Pearl",
    "哑光": "Matte",
    "曝光呼吸 · Exposure": "Exposure",
    "暗房滤色头 · Warmth": "Dichroic Head · Warmth",
    "扫描增益 · +EV 变亮": "Scan Gain · +EV Brighter",
    "印放曝光 · +EV 变暗": "Print Exposure · +EV Darker",
    "拷贝亮度 · +EV 变亮": "Print Light · +EV Brighter",
    "物理画幅 · Film Gate": "Film Format · Gate",
    "半格": "Half",
    "化学显影迫冲 · Push / Pull": "Development · Push / Pull",
    "标准 0": "Standard 0",
    "连续空间染料云颗粒": "Physical Dye-Cloud Grain",
    "石英发光日期后背": "Quartz Date Back",
    "自动读取 EXIF 拍摄日期": "Auto-read EXIF capture date",
    "恢复为照片 EXIF 拍摄日期": "Restore EXIF capture date",
    "快捷键 0-5 评分": "Rate with keys 0–5",
    "收藏/取消收藏": "Toggle Favorite",
    "智能测光": "Auto Meter",
    "将当前照片与另一张拼合为半格双联胶片": "Compose current photo into Half-Frame Diptych",
    "复位暗房": "Reset",

    // Film Catalog & Dock
    "全部胶片": "All Stocks",
    "35 款胶卷": "35 Film Stocks",
    "打开全部 35 款物理胶片库 (F)": "Open Full 35-Stock Film Vault (F)",
    "物理胶片库": "Physical Film Vault",
    "仅看招牌 6 款": "Curated 6 Only",
    "显示全部 35 款": "Show All 35",
    "在全部 35 款与招牌 6 款间切换": "Toggle between all 35 stocks and 6 flagship stocks",
    "搜索型号、品牌、ISO 或风格…": "Search stock, brand, ISO, or mood…",
    "清空搜索": "Clear Search",
    "完成": "Done",
    "彩色负片": "Color Negative",
    "电影卷": "Cinema",
    "反转片": "Slide / Reversal",
    "黑白胶片": "Black & White",
    "按 F 展开/收起 · 按 Esc 关闭": "Press F to toggle · Esc to close",
    "招牌": "Flagship",
    "当前使用 ✓": "Active ✓",
    "复古暖阳": "Golden Retro",
    "人文肤色": "Editorial Skin",
    "日系空气": "Airy Pastel",
    "电影夜景": "Neon Night",
    "浓郁反转": "Vivid Slide",
    "经典黑白": "Classic B&W",
    "柯达 Gold 200": "Kodak Gold 200",
    "柯达 Portra 400": "Kodak Portra 400",
    "富士 PRO 400H": "Fuji PRO 400H",
    "富士 Velvia 50": "Fuji Velvia 50",
    "柯达 Tri-X 400": "Kodak Tri-X 400",

    // Half-Frame Diptych Modal
    "半格双联暗房 · Half-Frame Diptych": "Half-Frame Diptych Studio",
    "半格双联拼图暗房": "Half-Frame Diptych Studio",
    "2 × 18×24mm → 135 帧": "2 × 18×24mm → 135 Frame",
    "⇄ 互换左右": "⇄ Swap L/R",
    "交换左右画面": "Swap left and right frames",
    "高分导出双联": "Export Diptych",
    "关闭": "Close",
    "左格 (A)": "Left (A)",
    "右格 (B)": "Right (B)",
    "装裱风格": "Frame Style",
    "135 齿孔片边": "135 Sprocket Border",
    "暗房黑边双联": "Darkroom Black Border",
    "画廊白边双联": "Gallery White Border",
    "画幅裁切": "Frame Aspect",
    "18×24 经典半格 (3:4)": "18×24 Classic Half-Frame (3:4)",
    "保留原图等高": "Keep Original Aspect",
    "中缝隔条": "Septum Bar",
    "正在用独立配方冲印双联预览…": "Rendering dual-recipe diptych preview…",

    // Mount Tab
    "外框模板": "Mount Templates",
    "外框模板 · 旧版留白": "Mount Templates · Legacy Mat",
    "无边框": "None",
    "取消装裱": "Remove Mount",
    "我的装裱预设": "My Mount Presets",
    "存为预设": "Save Preset",
    "预设名称": "Preset Name",
    "保存": "Save",
    "取消": "Cancel",
    "印上拍摄信息": "Imprint Shooting Info",
    "还原模板": "Reset Style",
    "不显示": "Off",
    "精简": "Compact",
    "完整": "Full",
    "自定义": "Custom",
    "画布比例": "Aspect",
    "自适应": "Auto",
    "原图比例": "Original",
    "纸色": "Paper",
    "字体": "Font",
    "模板默认": "Template Default",
    "无衬线": "Sans",
    "衬线": "Serif",
    "等宽": "Mono",
    "手写": "Script",
    "对齐": "Align",
    "默认": "Auto",
    "居左": "Left",
    "居中": "Center",
    "居右": "Right",
    "复制装裱到目录选图": "Copy Mount to Library Selection",
    "画廊留白": "Gallery Mat",
    "虚化悬浮": "Blur Float",
    "相机铭牌": "Camera Plate",
    "色卡留白": "Palette Mat",
    "拍立得相纸": "Instant Frame",
    "胶片片边": "Film Rebate",
    "齿孔片边": "Sprocket Border",
    "边距": "Border",
    "圆角": "Radius",
    "阴影": "Shadow",
    "虚化": "Blur",
    "字号": "Text Size",
    "相机": "Camera", "镜头": "Lens", "焦距": "Focal", "光圈": "Aperture", "快门": "Shutter", "日期": "Date", "胶卷": "Stock", "署名": "Signature",
    "署名或题注": "Signature or caption",

    // Color Grading Tab (grading.js & local.js)
    "微调": "Grading",
    "全局": "Global",
    "局部": "Masks",
    "风格": "Looks",
    "光线": "Light",
    "颜色": "Color",
    "质感": "Presence",
    "曲线": "Tone Curve",
    "八色 HSL": "8-Color HSL",
    "点颜色": "Point Color",
    "色彩分级": "Color Wheels",
    "细节": "Detail",
    "暗角": "Vignette",
    "光学氛围": "Atmosphere",
    "曝光": "Exposure",
    "对比度": "Contrast",
    "白色": "Whites",
    "黑色": "Blacks",
    "色温": "Temp",
    "色调": "Tint",
    "自然饱和度": "Vibrance",
    "饱和度": "Saturation",
    "白平衡吸管 · 点选中性灰": "WB Eyedropper · Pick Neutral Gray",
    "清晰度": "Clarity",
    "去朦胧": "Dehaze",
    "纹理": "Texture",
    "参数曲线": "Parametric Curve",
    "亮部": "Lights",
    "暗部": "Darks",
    "色相": "Hue",
    "亮度": "Luminance",
    "选取颜色": "Pick Color",
    "从照片取色": "Sample from Photo",
    "从照片选取颜色": "Pick color from photo",
    "色相偏移": "Hue Shift",
    "色相范围": "Hue Range",
    "饱和范围": "Sat Range",
    "亮度范围": "Lum Range",
    "平衡": "Balance",
    "混合": "Blending",
    "三轮并排": "3-Up Wheels",
    "单轮": "Single Wheel",
    "切换三轮或单轮": "Toggle 3-up or single wheel",
    "锐化": "Sharpen",
    "明度降噪": "Luma NR",
    "颜色降噪": "Color NR",
    "数量": "Amount",
    "中点": "Midpoint",
    "圆度": "Roundness",
    "羽化": "Feather",
    "高光保护": "Highlight Protect",
    "黑柔强度": "Black Mist",
    "扩散半径": "Mist Radius",
    "高光阈值": "Mist Threshold",
    "光晕暖度": "Mist Warmth",
    "直闪强度": "Direct Flash",
    "光衰范围": "Flash Falloff",
    "全部复位": "Reset All",
    "复位": "Reset",
    "复制": "Copy",
    "粘贴": "Paste",
    "预览": "Preview",
    "按住对比": "Hold Compare",
    "仅调色层 · 按住「预览」": "Grading layer · Hold Preview",
    "启用或关闭手工调色": "Enable or bypass manual color grading",
    "单组展开模式": "Single-group accordion mode",
    "红色": "Red", "橙色": "Orange", "黄色": "Yellow", "绿色": "Green", "青色": "Aqua", "蓝色": "Blue", "紫色": "Purple", "品红": "Magenta",

    // Local Masks & Presets & Reference Match (local.js)
    "选择主体": "Subject (AI)",
    "选择天空": "Sky (AI)",
    "画笔": "Brush",
    "线性": "Linear",
    "径向": "Radial",
    "亮度范围": "Luma Range",
    "颜色范围": "Color Range",
    "使用本机 AI 识别前景主体": "On-device Vision AI Subject mask",
    "使用本机 AI 识别天空": "On-device Core ML Sky mask",
    "主体": "Subject",
    "天空": "Sky",
    "叠加": "Overlay",
    "反选": "Invert",
    "移除": "Remove",
    "隐藏": "Hide",
    "显示": "Show",
    "涂抹": "Paint",
    "擦除": "Erase",
    "大小": "Size",
    "流动": "Flow",
    "不透明度": "Opacity",
    "亮度下限": "Luma Min",
    "亮度上限": "Luma Max",
    "范围": "Range",
    "蒙版": "Masks",
    "蒙版名称": "Mask Name",
    "参考图一键仿色": "Reference Look Match",
    "拖入参考图 / 点击选择照片": "Drop Reference Image / Click to Choose",
    "换参考图": "Change Ref",
    "应用所选方案": "Apply Proposal",
    "仿色强度": "Match Strength",
    "风格强度": "Look Strength",
    "一体化王牌风格": "Curated Signature Looks",
    "基础调色预设": "Base Grading Presets",
    "保存我的风格": "Save My Look",
    "保存为新预设": "Save as New Preset",
    "同时保存胶片底片与装裱": "Include Film Stock & Mount",
    "同时保存局部蒙版": "Include Local Masks",
    "归档": "Archive",
    "已归档": "Archived",
    "恢复": "Restore",
    "返回预设": "Back to Presets",
    "尚未保存预设": "No saved presets yet",
    "精准仿色": "Precision Match",
    "氛围增强": "Atmosphere+",
    "胶片克制": "Pure Film",

    // Photo / Geometry / Optics / Repair (photo.js)
    "裁剪": "Crop",
    "校正": "Optics",
    "修复": "Repair",
    "仿制": "Clone",
    "自由裁剪": "Free",
    "原始比例": "Original",
    "自定比例…": "Custom…",
    "拉直 °": "Straighten °",
    "左转 90°": "Rotate Left 90°",
    "右转 90°": "Rotate Right 90°",
    "参考网格": "Guide Grid",
    "三分线": "Rule of Thirds",
    "细网格": "Fine Grid",
    "中心线": "Center Cross",
    "水平透视": "Horizontal",
    "垂直透视": "Vertical",
    "镜头畸变": "Distortion",
    "光学暗角": "Lens Vignette",
    "横向色差": "Lateral CA",
    "红通道 ‰": "Red Fringe ‰",
    "蓝通道 ‰": "Blue Fringe ‰",
    "透视与畸变": "Perspective & Distortion",
    "自动识别镜头 EXIF": "Auto-Detected Lens Profile",
    "一键匹配镜头校正": "Auto-Apply Lens Profile",
    "内置光学库": "Built-in Lens DB",
    "焦段估算": "Focal Estimate",
    "修复点": "Spot Repairs",
    "半径": "Radius",
    "半径 %": "Radius %",
    "羽化 %": "Feather %",
    "不透明度 %": "Opacity %",
    "返回成片 · Return": "Done · Return",
    "正在批量导出…": "Batch exporting…",

    // Additional UI / Darkroom / Grading / Curated Look / Mount translations
    "RA-4 光面": "RA-4 Glossy",
    "RA-4 绒面": "RA-4 Pearl",
    "Baryta 哑光": "Baryta Matte",
    "2383 拷贝": "2383 Print",
    "正片透射": "Slide Trans.",
    "JPG 优化 · 开": "JPG Opt · On",
    "JPG 优化 · 关": "JPG Opt · Off",
    "柔和过渡": "Soft Roll-Off",
    "取色色卡": "Color Swatch",
    "机身": "Camera",
    "混色器": "Color Mixer",
    "明度": "Luminance",
    "强度": "Strength",
    "柔光半径": "Mist Radius",
    "直闪氛围": "Direct Flash",
    "RAW · 18% 灰卡": "RAW · 18% Gray Card",
    "清空全部筛选": "Clear All Filters",
    "按机身筛选": "Filter by Camera",
    "按镜头筛选": "Filter by Lens",
    "按 ISO 筛选": "Filter by ISO",
    "全部机身": "All Cameras",
    "全部镜头": "All Lenses",
    "全部 ISO": "All ISO",
    "多图同步对比 · 2-Up / 4-Up 选片台": "Multi-Photo Synced Compare · 2-Up / 4-Up",
    "滚轮/双击同步缩放至 400% · 拖拽同步平移核对对焦与锐度 · 一键星标收藏": "Scroll/double-click to sync-zoom to 400% · Drag to pan & check focus · Rate & favorite",
    "切换原片核焦或已调成片对比": "Toggle Focus Check (Original) or Graded view",
    "标记全部最佳": "Mark All Best",
    "关闭": "Close",
    "千禧直闪": "Y2K Flash",
    "冷感直闪": "Cool Flash",
    "日系空气": "Airy Fuji",
    "暖金怀旧": "Golden Nostalgia",
    "霓虹夜街": "Neon Night",
    "通透晴空": "Crisp Daylight",
    "复古宝丽来": "Instant Polaroid",
    "银盐街拍": "Silver Street",
    "电影青橙": "Teal & Orange",
    "低饱和杂志": "Editorial Muted",
    "柔光人像": "Soft Portrait",
    "日光暖调": "Warm Daylight",
    "冷影暖光": "Cool Shadows / Warm Highlights",
    "褪色低反差": "Faded Low Contrast",
    "黑白纪实": "B&W Documentary",
    "直闪 · 黑柔": "Flash · Mist",
    "蓝灰 · 粉肤": "Cool Slate · Rosy",
    "清透 · 轻雾": "Airy · Soft Mist",
    "颗粒强度": "Grain Strength",
    "光学光晕": "Optical Halation",
    "点击切换 100% / 适应": "Click to toggle 100% / Fit",
    "拖动调整右侧面板宽度（双击复位）": "Drag to resize inspector width (double-click to reset)",
    "拖动调整右侧面板高度（双击复位）": "Drag to resize inspector height (double-click to reset)",
    "拖动同时调整右侧面板宽高（双击复位）": "Drag to resize inspector width & height (double-click to reset)",
    "已复位右侧面板默认尺寸": "Reset inspector panel size",
    "请等待当前导出任务完成": "Please wait for the current export to finish",
    "显影导出中…": "Developing & Exporting…",
    "恢复胶片模拟和暗房设置": "Restore film emulation and darkroom settings",
    "关闭胶片模拟，直接在原片上调色": "Bypass film emulation and grade the original directly",
    "按住查看调色前的原片": "Hold to view ungraded original",
    "按住查看仅胶片效果": "Hold to view film-only render",
    "AI 调色提案审阅": "AI Grading Proposal Review",
    "AI 提案": "AI Proposal",
    "AI 调色建议": "AI Grading Suggestion",
    "分屏对比": "Split Compare",
    "采纳应用": "Accept & Apply",
    "存为新副本": "Save as Copy",
    "放弃": "Reject",
    "切换修改前与提案的实时分屏对比": "Toggle live Before / Proposal split comparison",
    "采纳此 AI 方案并保存（支持 ⌘Z 一步撤销）": "Accept and save this AI proposal (single ⌘Z undo)",
    "保留当前原编辑为主方案，并将此提案另存为新虚拟副本": "Keep your current edit as Primary and save this proposal as a new virtual copy",
    "放弃此提案并恢复原编辑（Esc）": "Reject this proposal and restore your previous edit (Esc)",
    "已采纳 AI 调色方案 · ⌘Z 可撤销": "Accepted AI proposal · ⌘Z to undo",
    "已放弃 AI 提案，已恢复原编辑状态": "Rejected AI proposal and restored previous edit",
    "修改前": "Before AI",
  };

  const PATTERNS = [
    [/^升级至 v(\d+)$/, "Upgrade to v$1"],
    [/^(\d+)\s*款$/, "$1 stocks"],
    [/^(\d+)\s*款胶卷$/, "$1 film stocks"],
    [/^(\d+)\s*张照片$/, "$1 photos"],
    [/^(\d+)\s*张照片\s*·\s*已选\s*(\d+)\s*张$/, "$1 photos · $2 selected"],
    [/^副本\s*(\d+)$/, "Copy $1"],
    [/^迫冲\s*\+(\d+)$/, "Push +$1"],
    [/^降冲\s*(-?\d+)$/, "Pull $1"],
    [/^标准\s*0$/, "Standard 0"],
    [/^已保存\s*(\d+)\/(\d+)\s*张$/, "Saved $1/$2"],
    [/^解码\s*([0-9.]+)\s*ms\s*·\s*显影\s*([0-9.]+)\s*ms$/, "Decode $1 ms · Dev $2 ms"],
    [/^微调\s*([0-9.]+)\s*ms\s*\(([^)]+)\)$/, "Grade $1 ms ($2)"],
    [/^微调\s*([0-9.]+)\s*ms$/, "Grade $1 ms"],
    [/^帧缓存\s*·\s*([0-9.]+)\s*ms$/, "Frame cache · $1 ms"],
    [/^底片缓存\s*·\s*([0-9.]+)\s*ms$/, "Negative cache · $1 ms"],
    [/^微调缓存\s*·\s*([0-9.]+)\s*ms$/, "Grade cache · $1 ms"],
    [/^秒切缓存\s*·\s*([0-9.]+)\s*ms$/, "Instant cache · $1 ms"],
    [/^已切换至「(.+)」$/, 'Switched to "$1"'],
    [/^已创建虚拟副本「(.+)」$/, 'Created virtual copy "$1"'],
    [/^已应用「(.+)」\s*·\s*⌘Z 撤销$/, 'Applied "$1" · ⌘Z to undo'],
    [/^已应用镜头配置：(.+)$/, "Applied lens profile: $1"],
    [/^已恢复 EXIF 日期：(.+)$/, "Restored EXIF date: $1"],
    [/^已批量导入\s*(\d+)\s*张照片到目录$/, "Imported $1 photos into catalog"],
    [/^已导入 1 张照片到目录$/, "Imported 1 photo into catalog"],
    [/^导出完成：(.+)$/, "Exported: $1"],
    [/^导出失败：(.+)$/, "Export failed: $1"],
    [/^相册\s*·\s*(.+)$/, "Album · $1"],
    [/^(.+)\s*·\s*Metal 3$/, "$1 · Metal 3"],
    [/^(.+)\s*·\s*修整预览$/, "$1 · Geometry Preview"],
    [/^复位(.+)$/, "Reset $1"],
  ];

  const origText = new WeakMap();
  const origAttrs = new WeakMap();
  const ATTRS = ["title", "placeholder", "aria-label"];

  function shortcuts(value) {
    if (window.KomaBridge?.platform !== "windows" || typeof value !== "string") return value;
    return value.replace(/⌘I/g, "Ctrl+O").replace(/⇧⌘/g, "Ctrl+Shift+").replace(/⌘/g, "Ctrl+");
  }
  if (window.KomaBridge?.platform === "windows") {
    for (const [zh, en] of Object.entries(ZH_TO_EN)) {
      if (zh.includes("⌘")) ZH_TO_EN[shortcuts(zh)] = shortcuts(en);
    }
  }

  let currentLang = (() => {
    try {
      const saved = localStorage.getItem("koma.lang");
      if (saved === "en" || saved === "zh") return saved;
    } catch (_) {}
    return "zh";
  })();

  function translateString(str) {
    if (typeof str !== "string" || !str) return str;
    const trimmed = str.trim();
    if (!trimmed) return str;
    if (ZH_TO_EN[trimmed]) {
      return str.replace(trimmed, ZH_TO_EN[trimmed]);
    }
    for (const [re, rep] of PATTERNS) {
      if (re.test(trimmed)) {
        return str.replace(trimmed, trimmed.replace(re, rep));
      }
    }
    return str;
  }

  function t(zh, enFallback) {
    return shortcuts(currentLang !== "en" ? zh : enFallback !== undefined ? enFallback : translateString(zh));
  }

  function applyNode(node) {
    if (!node) return;
    if (node.nodeType === Node.TEXT_NODE) {
      const parent = node.parentElement;
      if (!parent || parent.tagName === "SCRIPT" || parent.tagName === "STYLE") return;
      const cur = node.nodeValue || "";
      if (!cur.trim()) return;
      if (currentLang === "en") {
        // Always refresh cached source when JS mutates a text node to a fresh Chinese string
        if (/[\u4e00-\u9fff]/.test(cur)) {
          origText.set(node, cur);
        } else if (!origText.has(node)) {
          return;
        }
        const base = origText.get(node);
        const translated = shortcuts(translateString(base));
        if (translated !== cur) node.nodeValue = translated;
      } else if (origText.has(node) || cur.includes("⌘")) {
        const base = shortcuts(origText.get(node) ?? cur);
        if (base !== cur) node.nodeValue = base;
      }
      return;
    }
    if (node.nodeType !== Node.ELEMENT_NODE) return;
    const el = node;
    if (el.id === "btn-lang") return;
    for (const attr of ATTRS) {
      if (!el.hasAttribute(attr)) continue;
      const val = el.getAttribute(attr) || "";
      if (!val.trim()) continue;
      let map = origAttrs.get(el);
      if (currentLang === "en") {
        if (/[\u4e00-\u9fff]/.test(val)) {
          if (!map) { map = {}; origAttrs.set(el, map); }
          map[attr] = val;
        } else if (!map || !(attr in map)) {
          continue;
        }
        const tr = shortcuts(translateString(map[attr]));
        if (tr !== val) el.setAttribute(attr, tr);
      } else if ((map && attr in map) || val.includes("⌘")) {
        const display = shortcuts(map?.[attr] ?? val);
        if (display !== val) el.setAttribute(attr, display);
      }
    }
    for (let c = el.firstChild; c; c = c.nextSibling) {
      applyNode(c);
    }
  }

  let rafPending = false;
  let applying = false;
  const pendingNodes = new Set();
  const perfStats = { fullScans: 0, incrementalBatches: 0, skippedNumeric: 0 };

  function translateTree(root = document.body) {
    if (!root || applying) return;
    applying = true;
    try {
      if (root === document.body) perfStats.fullScans++;
      document.documentElement.lang = currentLang === "en" ? "en" : "zh-CN";
      document.title = currentLang === "en" ? "Koma — Physical Film Darkroom" : "Koma — 物理胶片暗房";
      applyNode(root);
      const btn = document.getElementById("btn-lang");
      if (btn) {
        btn.textContent = currentLang === "en" ? "中文" : "EN";
        btn.title = currentLang === "en" ? "切换至简体中文" : "Switch to English";
        btn.setAttribute("aria-label", btn.title);
      }
    } finally {
      applying = false;
    }
  }

  function flushPendingNodes() {
    rafPending = false;
    if (currentLang !== "en" || applying || pendingNodes.size === 0) {
      pendingNodes.clear();
      return;
    }
    const batch = Array.from(pendingNodes);
    pendingNodes.clear();
    applying = true;
    perfStats.incrementalBatches++;
    try {
      for (const node of batch) {
        if (!node || !node.isConnected) continue;
        // Skip node if an ancestor is already in the batch
        let p = node.parentNode;
        let covered = false;
        while (p) {
          if (batch.includes(p)) { covered = true; break; }
          p = p.parentNode;
        }
        if (!covered) applyNode(node);
      }
    } finally {
      applying = false;
    }
  }

  function enqueueNode(node) {
    if (!node || currentLang !== "en" || applying) return;
    pendingNodes.add(node);
    if (!rafPending) {
      rafPending = true;
      requestAnimationFrame(flushPendingNodes);
    }
  }

  function setLang(lang, notifyNative = true) {
    const next = lang === "en" ? "en" : "zh";
    currentLang = next;
    pendingNodes.clear();
    try { localStorage.setItem("koma.lang", next); } catch (_) {}
    translateTree(document.body);
    window.dispatchEvent(new CustomEvent("koma-lang-change", { detail: { lang: next } }));
    if (notifyNative) {
      try {
        window.KomaBridge?.post("setLanguage", { lang: next });
      } catch (_) {}
    }
    return next;
  }

  function init() {
    const obs = new MutationObserver((records) => {
      if (currentLang !== "en" || applying) return;
      for (const rec of records) {
        if (rec.type === "characterData") {
          const v = rec.target?.nodeValue || "";
          if (/[\u4e00-\u9fff]/.test(v)) enqueueNode(rec.target);
          else perfStats.skippedNumeric++;
        } else if (rec.type === "attributes" && rec.target?.nodeType === Node.ELEMENT_NODE) {
          const v = rec.target.getAttribute(rec.attributeName) || "";
          if (/[\u4e00-\u9fff]/.test(v)) enqueueNode(rec.target);
          else perfStats.skippedNumeric++;
        } else if (rec.type === "childList" && rec.addedNodes.length) {
          for (const n of rec.addedNodes) {
            if (n.nodeType === Node.ELEMENT_NODE) {
              enqueueNode(n);
            } else if (n.nodeType === Node.TEXT_NODE) {
              const v = n.nodeValue || "";
              if (/[\u4e00-\u9fff]/.test(v)) enqueueNode(n);
              else perfStats.skippedNumeric++;
            }
          }
        }
      }
    });
    if (document.body) {
      obs.observe(document.body, {
        childList: true,
        subtree: true,
        characterData: true,
        attributes: true,
        attributeFilter: ATTRS,
      });
      translateTree(document.body);
    }
  }

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", init);
  } else {
    init();
  }

  window.KomaI18n = {
    get lang() { return currentLang; },
    setLang,
    toggle(notifyNative = true) { return setLang(currentLang === "en" ? "zh" : "en", notifyNative); },
    t,
    shortcuts,
    translateTree,
    stats() { return { ...perfStats }; },
    dict: ZH_TO_EN,
  };
})();
