uint8 ACTIVE=0
uint8 LOST=1
uint8 REMOVED=2
uint8 state
# 首次和最近一次有效观测的时间差。未匹配时保持不变。
uint64 duration_ns
# 最近一次观测框。丢失或移除时不填 Header，避免误作当前帧观测。
vision_msgs/Detection2D last_detection
TrackPath path
