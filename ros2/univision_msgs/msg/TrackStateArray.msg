# 当前处理帧。轨迹身份由 key.camera_id、key.session_id 和 path.track_id 共同确定。
std_msgs/Header header
FrameKey key
TrackState[] tracks
