# 轨迹按原图像素坐标依次存放 x0, y0, x1, y1, ...，最多保留 64 次观测。
uint64 track_id
float32[<=128] xy
