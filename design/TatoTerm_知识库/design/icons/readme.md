# TatoTerm 图标

定稿方案见 `../TatoTerm Logo.dc.html` 的 8a。三个色值：底 `#1d2d3d`、提示符与光标 `#f2f2f3`、下划线 `#5980a6`。方角、无渐变、无透明边距。

| 文件 | 用途 |
| --- | --- |
| `tatoterm.svg` | 主图标，256 网格，Linux scalable |
| `tatoterm-16/24/32.svg` | 手工像素对齐版，小尺寸栅格化用 |
| `tatoterm-symbolic.svg` | 22×22 单色，底块 `currentColor`，glyph 由 mask 镂空 |
| `tatoterm-inverse.svg` | 反相版，深色任务栏 |
| `tatoterm-status.svg` | 托盘「已连接」，下划线缩到 w40 避开徽标 |
| `tatoterm-lockup.svg` / `-dark.svg` | 横向标志，浅底 / 深底 |
| `build.sh` | 生成 `.ico` 与 hicolor PNG 树 |

横向标志的两段文字用 `<text>` 引用 Barlow Condensed 与 IBM Plex Mono——分发前应转成轮廓（`inkscape --export-text-to-path`），否则在未装字体的机器上会回退。图标本身不含文字，无此问题。

## 构建

```sh
./build.sh
```

需要 `rsvg-convert`（librsvg）与 `icotool`（icoutils）；`optipng` 可选。产物在 `out/`。
