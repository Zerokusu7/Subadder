# Subadder 硬件素材

固定机箱由 JUCE 单独绘制并缓存；刻度也固定在底板上。旋钮和拨杆使用可重复生成的透明位图，不需要烘入整张面板。

- `knob-grip.png` 和 `knob-paddle.png`：两套正视旋钮，分别为三瓣握盘和两侧带平行握槽的一体旋钮。每套 145 帧、12 列，帧大小分别为 144 × 144 和 112 × 112 px。每帧按实际角度重新计算固定灯位下的斜面反光，并渲染对应的指针。
- `toggle-up.png`、`toggle-down.png`：共用固定轴心和六角底座，按两个空间倾角分别渲染收窄的轴颈和圆头。
- `octave-rail.png`：65 帧，每帧 48 × 240 px，9 列。按圆柱角度投影滚花，和 JUCE 绘制的档位数字共享滚动相位。
- `instrument.jpg` 是用户提供的正面参照图。JUCE 从中取样底板涂层、机箱边缘、螺丝、频谱窗框、读数窗边框和滚轮外壳。频谱、频段刻线和数值由插件实时绘制。

运行 `node tools/render-hardware.mjs` 重建三个控件的贴图。追加 `--knob-only` 或 `--wheel-only` 可单独重建旋钮底图或滚花图集。

下列提示词记录旧版五张静态素材的生成过程，这些文件保留作历史参考。

所有提示词以 `Use case: product-mockup. Production UI sprite, photoreal macro industrial studio rack hardware, hand-finished and physically shaded.` 开头，并以 `Diffused upper left key light, no perspective skew, no colored background, isolation on genuine transparent alpha, generous transparent margin, no other objects or lettering.` 结尾。每张图的主体提示词如下：

- `knob.png`：One blank large circular rotary knob, face-on orthographic as if attached to equipment. Thick matte black coarsely fluted 360-degree skirt, milled silver inner bevel, realistic silvery radial-brushed cap with subtle scuffs, highlights fall diagonally down-right. Face perfectly circular with concentric layers. No pointer, no ticks, no text. Mechanical studio audio rack knob. Tiny soft contact shadow. One object only.
- `toggle.png`：Single isolated authentic vintage recording console toggle switch, seen near-front ortho from operator. Hexagonal layered bright silver nut and black central socket, round polished nickel thick short lever projects down with clearly visible large domed ball tip, realistic highlights and contact shadow. Axis strictly centered and vertical. No labels, no LED, no panel, nothing else. Make thick layered metal hardware and lever clearly recognizable when rendered at 48 px.
- `drum.png`：Single blank rectangular inset OCTAVE drum hardware housing: open tall front window exposing a blank smoke-black cylindrical center drum, two broad diamond-knurled black nickel side grip rails, brushed bright metal bevel at rectangular perimeter, heavy contact shadows at top and bottom, inner face is dark graded with no lines and no characters. Front elevation, should be tall roughly 0.61 width to height. No digits marks label indicators or surrounding panel.
- `display.png`：Single isolated horizontal rectangular blank amber vacuum fluorescent electronic display window, front orthographic, outer 3.6:1 proportions, substantial narrow aged silver chamfer with screwed-in appearance but no screws, deep dark warm-black glass, subtle restrained upper-left curved specular reflection and soft warm amber diffusion inside at lower edge, dark uniform middle 80 percent left empty for UI text. No numbers or letters, no marks or ticks, no surrounding panel.
- `spectrum-bezel.png`：Single empty rectangular instrument-window bezel for a studio audio rack spectrum analyzer, front orthographic. Overall aspect approximately 4.1:1, matte gunmetal exterior with broad square stepped flanges and rounded glass socket, faint scratched chrome lip inside, rich dark inset shadow on upper edge, tiny Phillips screws exactly at the 4 corners of flange. Center is empty almost-black tobacco tinted glass, subtle corner reflection only, no text or marks or spectrum. One object, transparent outside.
- `rating-plate.png` 与 `rating-plate-s075/s100/s150.png`：用户提供的 AC 铭牌及三档预缩素材（`.build/make_rating_plate.py` 生成）。**该铭牌已从 UI 移除，不再编入二进制**，文件仅留档；SUB 2 卡片右下空区现在保持留白。
- `subcorpmark-*.png`、`subcorpmark.png`：原先 SUB 2 右下角的 COPY MACHINE 笔刷字标（母版 3668×1680）及其三档素材、丝印/投影版。**同样已不再绘制、不再编入二进制**，仅留档；对应生成脚本 `.build/make_mark_levels.py`、`.build/make_engraved_mark.py` 保留。
- `subadder-logo.png`：用户提供的 SUBADDER 字标母版，667 × 109，替换原先左上角的文字排版；同样由 `.build/make_mark_levels.py` 生成三档 `subadder-logo-s075/s100/s150.png`（156×26 / 208×34 / 312×51 px），逻辑尺寸 208 × 34，落在画布 (51, 15)。
  这块图不能画进 `Canvas` 的缓存里：缓存按逻辑分辨率 1100×680 渲染，再被 UI 变换放大，画进去会被二次插值模糊。所以它在 `Canvas::paint` 里、`drawImageAt(cache)` 之后按设备像素 1:1 绘制，丝印规则线起点相应右移到 `kLogoRuleX = 296`。
- 字标素材由用户提供，公开版或第三方分发前需确认授权。
