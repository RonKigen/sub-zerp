import 'package:flutter/material.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:camera/camera.dart';
import '../services/camera_service.dart';
import '../services/subtitle_engine.dart';
import '../services/subtitle_engine_ffi.dart';
import '../models/speech_result.dart';
import '../models/subtitle_config.dart';

final cameraServiceProvider = ChangeNotifierProvider<CameraService>((ref) {
  return CameraService();
});

class CameraPreviewWidget extends ConsumerStatefulWidget {
  const CameraPreviewWidget({super.key});

  @override
  ConsumerState<CameraPreviewWidget> createState() =>
      _CameraPreviewWidgetState();
}

class _CameraPreviewWidgetState extends ConsumerState<CameraPreviewWidget> {
  @override
  Widget build(BuildContext context) {
    final cameraService = ref.watch(cameraServiceProvider);

    if (!cameraService.isInitialized || cameraService.controller == null) {
      return const Center(child: CircularProgressIndicator());
    }

    return Stack(
      children: [
        // Camera preview
        SizedBox.expand(
          child: FittedBox(
            fit: BoxFit.cover,
            child: SizedBox(
              width: cameraService.controller!.value.previewSize!.height,
              height: cameraService.controller!.value.previewSize!.width,
              child: CameraPreview(cameraService.controller!),
            ),
          ),
        ),

        // Subtitle overlay (managed by C++ engine)
        const SubtitleOverlay(),

        // Performance overlay
        Positioned(top: 40, right: 16, child: PerformanceOverlay()),

        // Status indicator
        Positioned(top: 40, left: 16, child: StatusIndicator()),

        // Camera controls
        Positioned(bottom: 16, left: 16, right: 16, child: CameraControls()),
      ],
    );
  }
}

class SubtitleOverlay extends ConsumerWidget {
  const SubtitleOverlay({super.key});

  @override
  Widget build(BuildContext context, WidgetRef ref) {
    final subtitleEngine = ref.watch(subtitleEngineProvider);

    return StreamBuilder<SpeechResult>(
      stream: subtitleEngine.speechStream,
      builder: (context, snapshot) {
        if (!snapshot.hasData) {
          return const SizedBox.shrink();
        }

        final result = snapshot.data!;
        final config = subtitleEngine.config;

        return Positioned(
          bottom: config.subtitlePositionY.toDouble(),
          left: 16,
          right: 16,
          child: Container(
            padding: const EdgeInsets.all(12),
            decoration: BoxDecoration(
              color: Color(
                int.parse(config.backgroundColorHex.replaceFirst('#', '0x')),
              ),
              borderRadius: BorderRadius.circular(8),
              border: config.enableDropShadow
                  ? Border.all(color: Colors.black26, width: 1)
                  : null,
            ),
            child: Column(
              mainAxisSize: MainAxisSize.min,
              children: [
                // Original text
                Text(
                  result.text,
                  style: TextStyle(
                    color: Color(
                      int.parse(config.textColorHex.replaceFirst('#', '0x')),
                    ),
                    fontSize: config.subtitleFontSize.toDouble(),
                    fontFamily: config.fontFamily,
                    fontWeight: FontWeight.w600,
                    shadows: config.enableDropShadow
                        ? [
                            const Shadow(
                              offset: Offset(1, 1),
                              blurRadius: 2,
                              color: Colors.black54,
                            ),
                          ]
                        : null,
                  ),
                  textAlign: TextAlign.center,
                  maxLines: config.maxSubtitleLines,
                  overflow: TextOverflow.ellipsis,
                ),

                // Translated text (if available)
                if (result.translatedText != null &&
                    result.translatedText!.isNotEmpty &&
                    config.enableTranslation)
                  Padding(
                    padding: const EdgeInsets.only(top: 4),
                    child: Text(
                      result.translatedText!,
                      style: TextStyle(
                        color: Color(
                          int.parse(
                            config.textColorHex.replaceFirst('#', '0x'),
                          ),
                        ).withValues(alpha: 0.8),
                        fontSize: (config.subtitleFontSize * 0.9).toDouble(),
                        fontFamily: config.fontFamily,
                        fontStyle: FontStyle.italic,
                      ),
                      textAlign: TextAlign.center,
                      maxLines: config.maxSubtitleLines,
                      overflow: TextOverflow.ellipsis,
                    ),
                  ),
              ],
            ),
          ),
        );
      },
    );
  }
}

class PerformanceOverlay extends ConsumerWidget {
  const PerformanceOverlay({super.key});

  @override
  Widget build(BuildContext context, WidgetRef ref) {
    final metricsAsync = ref.watch(performanceMetricsProvider);

    return metricsAsync.when(
      data: (metrics) => Container(
        padding: const EdgeInsets.all(8),
        decoration: BoxDecoration(
          color: Colors.black54,
          borderRadius: BorderRadius.circular(4),
        ),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          mainAxisSize: MainAxisSize.min,
          children: [
            Text(
              'FPS: ${metrics.fps.toStringAsFixed(1)}',
              style: const TextStyle(
                color: Colors.white,
                fontSize: 12,
                fontFamily: 'monospace',
              ),
            ),
            Text(
              'Render: ${metrics.avgRenderTime.toStringAsFixed(1)}ms',
              style: const TextStyle(
                color: Colors.white,
                fontSize: 12,
                fontFamily: 'monospace',
              ),
            ),
            Text(
              'Drop: ${(metrics.dropRate * 100).toStringAsFixed(1)}%',
              style: TextStyle(
                color: metrics.dropRate > 0.1 ? Colors.red : Colors.green,
                fontSize: 12,
                fontFamily: 'monospace',
              ),
            ),
          ],
        ),
      ),
      loading: () => const SizedBox.shrink(),
      error: (_, __) => const SizedBox.shrink(),
    );
  }
}

class StatusIndicator extends ConsumerWidget {
  const StatusIndicator({super.key});

  @override
  Widget build(BuildContext context, WidgetRef ref) {
    final subtitleEngine = ref.watch(subtitleEngineProvider);

    return StreamBuilder<String>(
      stream: subtitleEngine.statusStream,
      builder: (context, snapshot) {
        final status = snapshot.data ?? 'Unknown';
        final isListening = subtitleEngine.isListening;

        return Container(
          padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 6),
          decoration: BoxDecoration(
            color: isListening ? Colors.red : Colors.grey,
            borderRadius: BorderRadius.circular(16),
          ),
          child: Row(
            mainAxisSize: MainAxisSize.min,
            children: [
              Icon(
                isListening ? Icons.mic : Icons.mic_off,
                color: Colors.white,
                size: 16,
              ),
              const SizedBox(width: 4),
              Text(
                status,
                style: const TextStyle(
                  color: Colors.white,
                  fontSize: 12,
                  fontWeight: FontWeight.w500,
                ),
              ),
            ],
          ),
        );
      },
    );
  }
}

class CameraControls extends ConsumerWidget {
  const CameraControls({super.key});

  @override
  Widget build(BuildContext context, WidgetRef ref) {
    final cameraService = ref.watch(cameraServiceProvider);
    final subtitleEngine = ref.watch(subtitleEngineProvider);

    return Container(
      padding: const EdgeInsets.all(16),
      decoration: BoxDecoration(
        color: Colors.black54,
        borderRadius: BorderRadius.circular(12),
      ),
      child: Row(
        mainAxisAlignment: MainAxisAlignment.spaceEvenly,
        children: [
          // Record button
          GestureDetector(
            onTap: () async {
              if (subtitleEngine.isListening) {
                await subtitleEngine.stopListening();
                await cameraService.stopStreaming();
              } else {
                await cameraService.startStreaming();
                await subtitleEngine.startListening();
              }
            },
            child: Container(
              width: 60,
              height: 60,
              decoration: BoxDecoration(
                color: subtitleEngine.isListening ? Colors.red : Colors.white,
                shape: BoxShape.circle,
              ),
              child: Icon(
                subtitleEngine.isListening ? Icons.stop : Icons.play_arrow,
                color: subtitleEngine.isListening ? Colors.white : Colors.black,
                size: 32,
              ),
            ),
          ),

          // Switch camera button
          IconButton(
            onPressed: () async {
              await cameraService.switchCamera();
            },
            icon: const Icon(
              Icons.flip_camera_ios,
              color: Colors.white,
              size: 28,
            ),
          ),

          // Settings button
          IconButton(
            onPressed: () {
              _showSettingsModal(context, ref);
            },
            icon: const Icon(Icons.settings, color: Colors.white, size: 28),
          ),

          // Stats button
          IconButton(
            onPressed: () {
              _showStatsModal(context, ref);
            },
            icon: const Icon(Icons.analytics, color: Colors.white, size: 28),
          ),
        ],
      ),
    );
  }

  void _showSettingsModal(BuildContext context, WidgetRef ref) {
    showModalBottomSheet(
      context: context,
      isScrollControlled: true,
      backgroundColor: Colors.transparent,
      builder: (context) => const SettingsModal(),
    );
  }

  void _showStatsModal(BuildContext context, WidgetRef ref) {
    showModalBottomSheet(
      context: context,
      backgroundColor: Colors.transparent,
      builder: (context) => const StatsModal(),
    );
  }
}

class SettingsModal extends ConsumerStatefulWidget {
  const SettingsModal({super.key});

  @override
  ConsumerState<SettingsModal> createState() => _SettingsModalState();
}

class _SettingsModalState extends ConsumerState<SettingsModal> {
  @override
  Widget build(BuildContext context) {
    final subtitleEngine = ref.watch(subtitleEngineProvider);
    final config = subtitleEngine.config;

    return Container(
      height: MediaQuery.of(context).size.height * 0.8,
      decoration: const BoxDecoration(
        color: Colors.white,
        borderRadius: BorderRadius.only(
          topLeft: Radius.circular(20),
          topRight: Radius.circular(20),
        ),
      ),
      child: Column(
        children: [
          // Handle bar
          Container(
            width: 40,
            height: 4,
            margin: const EdgeInsets.only(top: 12),
            decoration: BoxDecoration(
              color: Colors.grey[300],
              borderRadius: BorderRadius.circular(2),
            ),
          ),

          // Title
          const Padding(
            padding: EdgeInsets.all(16),
            child: Text(
              'Settings',
              style: TextStyle(fontSize: 24, fontWeight: FontWeight.bold),
            ),
          ),

          // Settings list
          Expanded(
            child: ListView(
              padding: const EdgeInsets.symmetric(horizontal: 16),
              children: [
                // Target language
                ListTile(
                  title: const Text('Target Language'),
                  subtitle: Text(config.targetLanguage.toUpperCase()),
                  trailing: const Icon(Icons.arrow_forward_ios),
                  onTap: () => _showLanguagePicker(context, ref),
                ),

                // Font size
                ListTile(
                  title: const Text('Font Size'),
                  subtitle: Slider(
                    value: config.subtitleFontSize.toDouble(),
                    min: 12,
                    max: 48,
                    divisions: 18,
                    label: config.subtitleFontSize.toString(),
                    onChanged: (value) {
                      _updateConfig(
                        ref,
                        config.copyWith(subtitleFontSize: value.toInt()),
                      );
                    },
                  ),
                ),

                // Enable translation
                SwitchListTile(
                  title: const Text('Enable Translation'),
                  subtitle: const Text('Translate speech to target language'),
                  value: config.enableTranslation,
                  onChanged: (value) {
                    _updateConfig(
                      ref,
                      config.copyWith(enableTranslation: value),
                    );
                  },
                ),

                // Enable drop shadow
                SwitchListTile(
                  title: const Text('Drop Shadow'),
                  subtitle: const Text('Add shadow to subtitle text'),
                  value: config.enableDropShadow,
                  onChanged: (value) {
                    _updateConfig(
                      ref,
                      config.copyWith(enableDropShadow: value),
                    );
                  },
                ),

                // Confidence threshold
                ListTile(
                  title: const Text('Confidence Threshold'),
                  subtitle: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Text('${(config.confidenceThreshold * 100).toInt()}%'),
                      Slider(
                        value: config.confidenceThreshold,
                        min: 0.1,
                        max: 1.0,
                        divisions: 18,
                        onChanged: (value) {
                          _updateConfig(
                            ref,
                            config.copyWith(confidenceThreshold: value),
                          );
                        },
                      ),
                    ],
                  ),
                ),

                // RTMP Streaming
                const Divider(),
                const ListTile(
                  title: Text(
                    'RTMP Streaming',
                    style: TextStyle(fontWeight: FontWeight.bold),
                  ),
                ),

                SwitchListTile(
                  title: const Text('Enable RTMP'),
                  subtitle: const Text('Stream to RTMP server'),
                  value: config.enableRTMPStreaming,
                  onChanged: (value) {
                    _updateConfig(
                      ref,
                      config.copyWith(enableRTMPStreaming: value),
                    );
                  },
                ),

                if (config.enableRTMPStreaming) ...[
                  ListTile(
                    title: const Text('Server URL'),
                    subtitle: Text(
                      config.rtmpServerUrl.isEmpty
                          ? 'Not set'
                          : config.rtmpServerUrl,
                    ),
                    trailing: const Icon(Icons.edit),
                    onTap: () => _showTextInput(
                      context,
                      'RTMP Server URL',
                      config.rtmpServerUrl,
                      (value) {
                        _updateConfig(
                          ref,
                          config.copyWith(rtmpServerUrl: value),
                        );
                      },
                    ),
                  ),

                  ListTile(
                    title: const Text('Stream Key'),
                    subtitle: Text(
                      config.rtmpStreamKey.isEmpty ? 'Not set' : '••••••••',
                    ),
                    trailing: const Icon(Icons.edit),
                    onTap: () => _showTextInput(
                      context,
                      'RTMP Stream Key',
                      config.rtmpStreamKey,
                      (value) {
                        _updateConfig(
                          ref,
                          config.copyWith(rtmpStreamKey: value),
                        );
                      },
                    ),
                  ),
                ],
              ],
            ),
          ),
        ],
      ),
    );
  }

  void _updateConfig(WidgetRef ref, SubtitleConfig newConfig) {
    ref.read(subtitleEngineProvider).updateConfiguration(newConfig);
  }

  void _showLanguagePicker(BuildContext context, WidgetRef ref) {
    // Implementation for language picker
  }

  void _showTextInput(
    BuildContext context,
    String title,
    String initialValue,
    Function(String) onChanged,
  ) {
    // Implementation for text input dialog
  }
}

class StatsModal extends ConsumerWidget {
  const StatsModal({super.key});

  @override
  Widget build(BuildContext context, WidgetRef ref) {
    final cameraService = ref.watch(cameraServiceProvider);
    final metricsAsync = ref.watch(performanceMetricsProvider);

    return Container(
      height: 400,
      decoration: const BoxDecoration(
        color: Colors.white,
        borderRadius: BorderRadius.only(
          topLeft: Radius.circular(20),
          topRight: Radius.circular(20),
        ),
      ),
      child: Column(
        children: [
          // Handle bar
          Container(
            width: 40,
            height: 4,
            margin: const EdgeInsets.only(top: 12),
            decoration: BoxDecoration(
              color: Colors.grey[300],
              borderRadius: BorderRadius.circular(2),
            ),
          ),

          // Title
          const Padding(
            padding: EdgeInsets.all(16),
            child: Text(
              'Performance Statistics',
              style: TextStyle(fontSize: 20, fontWeight: FontWeight.bold),
            ),
          ),

          Expanded(
            child: Padding(
              padding: const EdgeInsets.symmetric(horizontal: 16),
              child: metricsAsync.when(
                data: (metrics) {
                  final cameraStats = cameraService.getStats();

                  return ListView(
                    children: [
                      _buildStatCard('Rendering', [
                        _buildStatRow(
                          'FPS',
                          '${metrics.fps.toStringAsFixed(1)}',
                        ),
                        _buildStatRow(
                          'Render Time',
                          '${metrics.avgRenderTime.toStringAsFixed(1)}ms',
                        ),
                        _buildStatRow(
                          'Frames Processed',
                          metrics.framesProcessed.toString(),
                        ),
                        _buildStatRow(
                          'Frames Dropped',
                          metrics.framesDropped.toString(),
                        ),
                        _buildStatRow(
                          'Drop Rate',
                          '${(metrics.dropRate * 100).toStringAsFixed(2)}%',
                        ),
                      ]),

                      const SizedBox(height: 16),

                      _buildStatCard('Camera', [
                        _buildStatRow(
                          'Resolution',
                          '${cameraStats.resolution?.width.toInt()}x${cameraStats.resolution?.height.toInt()}',
                        ),
                        _buildStatRow(
                          'Camera FPS',
                          '${cameraStats.fps.toStringAsFixed(1)}',
                        ),
                        _buildStatRow(
                          'Total Frames',
                          cameraStats.totalFrames.toString(),
                        ),
                        _buildStatRow(
                          'Streaming',
                          cameraStats.isStreaming ? 'Active' : 'Inactive',
                        ),
                      ]),

                      const SizedBox(height: 16),

                      _buildStatCard('Queue', [
                        _buildStatRow(
                          'Queue Depth',
                          metrics.queueDepth.toString(),
                        ),
                        _buildStatRow(
                          'Status',
                          metrics.queueDepth > 10 ? 'Overloaded' : 'Normal',
                        ),
                      ]),
                    ],
                  );
                },
                loading: () => const Center(child: CircularProgressIndicator()),
                error: (error, stack) => Center(child: Text('Error: $error')),
              ),
            ),
          ),
        ],
      ),
    );
  }

  Widget _buildStatCard(String title, List<Widget> children) {
    return Card(
      child: Padding(
        padding: const EdgeInsets.all(16),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Text(
              title,
              style: const TextStyle(fontSize: 16, fontWeight: FontWeight.bold),
            ),
            const SizedBox(height: 8),
            ...children,
          ],
        ),
      ),
    );
  }

  Widget _buildStatRow(String label, String value) {
    return Padding(
      padding: const EdgeInsets.symmetric(vertical: 2),
      child: Row(
        mainAxisAlignment: MainAxisAlignment.spaceBetween,
        children: [
          Text(label),
          Text(
            value,
            style: const TextStyle(
              fontFamily: 'monospace',
              fontWeight: FontWeight.w600,
            ),
          ),
        ],
      ),
    );
  }
}
