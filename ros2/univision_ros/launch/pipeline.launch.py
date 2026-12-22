"""Launch one camera namespace in separate processes or a component container."""

from launch import LaunchDescription
from launch.actions import DeclareLaunchArgument, OpaqueFunction
from launch.substitutions import LaunchConfiguration
from launch_ros.actions import ComposableNodeContainer, Node
from launch_ros.descriptions import ComposableNode
from launch_ros.parameter_descriptions import ParameterValue

# 用 stream_ 前缀区分相机和编码参数，url 沿用既有启动接口。
_STREAM_DEFAULTS = {
    'source': 'annotated',
    'width': 0,
    'height': 0,
    'fps': 30,
    'encoder': 'x264enc',
    'bitrate_kbps': 2500,
    'gop': 0,
    'capacity': 3,
    'transport': 'tcp',
    'reconnect': True,
    'reconnect_interval_ms': 0,
}


def _nodes(context):
    """Keep parameters identical across deployment modes."""
    def value(name):
        return LaunchConfiguration(name).perform(context)

    namespace = value('namespace')
    params = {
        'Camera': {
            'device': value('device'),
            'source_type': value('source_type'),
            'source_path': ParameterValue(value('source_path'), value_type=str),
            **{key: int(value(key)) for key in ("width", "height", "fps")},
            "format": value("format"),
            'camera_id': int(value('camera_id')),
            'frame_id': value('frame_id'),
            'camera_info_url': value('camera_info_url'),
        },
        'Detection': {
            'model': value('model'), 'backend': value('backend'),
            'preprocess': value('preprocess'),
        },
        'Tracking': {
            'rules': ParameterValue(value('rules'), value_type=str),
            'max_missing': int(value('max_missing')),
        },
        'Event': {},
        'Visualization': {
            'sync_mode': value('sync_mode'),
            'cache_capacity': int(value('cache_capacity')),
            'timeout_ms': int(value('timeout_ms')),
            'preview_ms': int(value('preview_ms')),
        },
        'Diagnostics': {},
    }
    # 空字符串表示不调整设备，显式传入的零增益必须保留。
    for key in ('exposure_100us', 'gain'):
        control = value(key)
        if control:
            params['Camera'][key] = int(control)
    if value('url'):
        stream = {
            key: ParameterValue(value('stream_' + key), value_type=type(default))
            for key, default in _STREAM_DEFAULTS.items()
        }
        params['Stream'] = {'url': value('url'), **stream}

    if value('mode') == 'process':
        return [
            Node(package='univision_ros', executable=name.lower() + '_node',
                 namespace=namespace, parameters=[parameters])
            for name, parameters in params.items()
        ]

    components = [
        ComposableNode(
            package='univision_ros',
            plugin=f'uniice::vision::ros::{name}Node',
            namespace=namespace,
            parameters=[parameters],
            extra_arguments=[{'use_intra_process_comms': True}])
        for name, parameters in params.items()
    ]
    return [
        ComposableNodeContainer(
            package='rclcpp_components', executable='component_container_mt',
            name='vision_container', namespace=namespace,
            composable_node_descriptions=components, output='screen')
    ]


def generate_launch_description():
    defaults = {
        'namespace': '/univision/front',
        'device': '/dev/video0',
        'source_path': '',
        'width': '640',
        'height': '480',
        'fps': '30',
        'format': 'yuyv',
        'exposure_100us': '',
        'gain': '',
        'camera_id': '0',
        'frame_id': 'front_optical',
        'camera_info_url': '',
        'backend': 'onnx',
        'preprocess': 'auto',
        'sync_mode': 'exact',
        'cache_capacity': '8',
        'timeout_ms': '500',
        'preview_ms': '0',
        'rules': 'events: []',
        'max_missing': '30',
        'url': '',
        **{'stream_' + key: str(default).lower()
           for key, default in _STREAM_DEFAULTS.items()},
    }
    return LaunchDescription([
        DeclareLaunchArgument('model'),
        DeclareLaunchArgument('source_type', default_value='device',
                              choices=['device', 'directory', 'video', 'image']),
        DeclareLaunchArgument('mode', default_value='component',
                              choices=['process', 'component']),
        *[DeclareLaunchArgument(key, default_value=value)
          for key, value in defaults.items()],
        OpaqueFunction(function=_nodes),
    ])
