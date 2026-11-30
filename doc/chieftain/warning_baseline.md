# `/W4` 警告基线（P0.2）

| 项 | 值 |
| --- | --- |
| 记录时间 | 2026-12-01 |
| 基线 commit | P0.2 构建骨架 |
| 编译选项 | `/std:c++latest /Zc:__cplusplus /permissive- /utf-8 /W4` |
| template_debug | **0 warnings** |
| template_release | **0 warnings** |

## 门禁含义

G0b 要求 `/W4` **零新增警告**：任何一次 `scripts/build-all.bat` 的日志里出现 `warning C` 即视为该子阶段未过门。

## 已采用的收敛手段

- `_CRT_SECURE_NO_WARNINGS=1`：`tests/sim_cli/main.cpp` 用 `std::fopen` 写/读 golden 文件（避免 `<fstream>` 在 `_HAS_EXCEPTIONS=0` 下的异常路径），触发 C4996 弃用警告，故在构建层统一关闭该弃用提示。
- 该宏只影响 MSVC 的 CRT 弃用提示，不改变行为。

## 复核方式

```powershell
python -m SCons target=template_debug gdext=no -j8 2>&1 | Select-String 'warning C'
python -m SCons target=template_release gdext=no -j8 2>&1 | Select-String 'warning C'
```

两条命令都应无输出（增量构建时需先改动源文件才会重新编译；完整复核用 `python -m SCons -c` 后重编）。
