# GC2145 720p30 的 DVP 采样沿排查记录

## 复现条件

在 WT9932S31-TINY 上连接 GC2145 模组，使用 ESP-IDF v6.1。传感器工作在 1280×720 UYVY 模式，XCLK 为 24 MHz，水平消隐 HB 为 342，垂直消隐 VB 为 17。J2 用于查看串口，J1 通过高速 USB 输出 MJPEG。 [GC2145 模式配置](wt_bsp_dvp_gc2145.c) · [DVP 转 UVC 示例](../../../../../../examples/media/dvp_to_uvc/README.md)

默认采样沿下，主机画面会短暂闪绿，偶尔断流。一次连续 100 秒的采样收到 2,989 帧，逐帧筛出 396 帧带有明显绿块。典型异常只持续一帧，画面从某一行开始变成绿紫色，呈现 UYVY 字节错位的特征。

## 定位过程

ESP-IDF 的 DVP 驱动从 DMA 描述符读取实际接收长度，但原始 UYVY 帧回调上报的是配置容量。排查时直接统计 DMA 描述符中的长度和每帧结束时的 FIFO 溢出标志。720p UYVY 的有效长度应为 1,843,200 字节。

隔离测试关闭 J1 USB，依次运行纯 DVP、DVP 加硬件 JPEG、纯 DVP 复测。两种 PCLK 采样沿使用相同的传感器时序、64 字节 DMA burst 和诊断缓冲。诊断缓冲每块额外留 8 行容量，使长度异常时仍可观察后续帧。每组预热 2 秒，再测量约 20 秒。

| 工况 | 每次采集帧数 | 默认沿长度异常 | 默认沿溢出标志 | 反相后长度异常 | 反相后溢出标志 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 纯 DVP | 601 | 192 | 117 | 0 | 0 |
| DVP 加硬件 JPEG | 601 | 183 | 112 | 0 | 0 |
| 纯 DVP 复测 | 601 | 140 | 76 | 0 | 0 |
| 合计 | 1,803 | 515 | 305 | 0 | 0 |

纯 DVP 就能复现长度异常，坏帧在 JPEG 编码前已经产生。反转 S31 接收端的 PCLK 采样沿后，三组测试的 DMA 长度均恢复正确，FIFO 溢出标志也未再出现。

## 驱动配置

S31 的 LCD 和 CAM 共用核心时钟。[DVP 接收驱动](../../wt_bsp_dvp.c) 确认两个外设都空闲后，保存时钟源和分频，选择 120 MHz 时钟并设置为一分频。ESP-IDF v6.1.1 起，驱动还需显式申请 `SOC_MOD_CLK_PLL_F120M`。关闭相机或打开失败时，驱动恢复原配置并释放时钟引用。传感器的 24 MHz XCLK 仍由 APLL 分频提供。

[GC2145 的 UYVY 和 RGB565 两个 720p30 模式](wt_bsp_dvp_gc2145.c) 都配置了 `invert_pclk = true`。ESP-IDF 初始化控制器时会清零 `CAM_CLK_INV`，因此 `open_capture()` 在 `esp_cam_new_dvp_ctlr()` 成功后应用模式的采样沿设置。

```c
cam_ll_enable_invert_pclk(CAM_LL_GET_HW(0), sensor->invert_pclk);
```

## 早期 UVC 实板验证

当时的临时固件恢复原始 DMA 缓冲容量，仅将接收端 PCLK 反相。完整 UVC 链路连续运行约 75 秒，逐帧检查 2,250 帧，主机实收 **30.01 FPS**，最大帧间隔约 34.03 ms，未检出绿闪、断流或串口警告和错误。重新开流后又检查 240 帧，未检出绿闪。

```log
I (1077) wt_bsp_dvp_gc2145: GC2145 PID=0x2145, configured for 1280x720 UYVY
I (1259) dvp_to_uvc: DVP to JPEG first frame: 1280x720, 35326 bytes
I (1261) dvp_to_uvc: UVC ready on J1: 1280x720 MJPEG at 30 FPS
```

以上结果适用于 WT9932S31-TINY 与 GC2145 720p30 组合。其他传感器模式默认保留原采样沿。
