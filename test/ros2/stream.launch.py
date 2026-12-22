"""将同一组参数交给独立节点或组件容器，采集与检测由测试进程提供。"""

from launch import LaunchDescription
from launch.actions import DeclareLaunchArgument, OpaqueFunction
from launch.substitutions import LaunchConfiguration
from launch_ros.actions import ComposableNodeContainer, Node
from launch_ros.descriptions import ComposableNode


def _start(context):
    params = {
        'Tracking': {},
        'Visualization': {},
        'Event': {},
        'Diagnostics': {},
        'Stream': {'url': 'rtsp://media:8554/sync', 'fps': 10},
    }
    if LaunchConfiguration('mode').perform(context) == 'process':
        return [
            Node(package='univision_ros', executable=name.lower() + '_node',
                 parameters=[values])
            for name, values in params.items()
        ]
    return [
        ComposableNodeContainer(
            package='rclcpp_components', executable='component_container_mt',
            name='test_container', namespace='/',
            composable_node_descriptions=[
                ComposableNode(
                    package='univision_ros',
                    plugin=f'uniice::vision::ros::{name}Node',
                    parameters=[values],
                    extra_arguments=[{'use_intra_process_comms': True}])
                for name, values in params.items()
            ])
    ]


def generate_launch_description():
    return LaunchDescription([
        DeclareLaunchArgument('mode', choices=['process', 'component']),
        OpaqueFunction(function=_start),
    ])
