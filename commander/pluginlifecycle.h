#ifndef PLUGINLIFECYCLE_H
#define PLUGINLIFECYCLE_H

class QDltFile;
class QDltPluginManager;

/* dlt-commander is a headless tool: plugin decoding is not triggered by a
 * GUI user interaction. */
inline constexpr int kDecodeNotTriggeredByUser = 0;

/* Run the viewer plugin lifecycle of the GUI indexing phase once over the
 * whole file: initFileStart() -> initMsg() -> decode -> initMsgDecoded() ->
 * initFileFinish().
 *
 * The exports decode the messages again and rely on the plugin state that is
 * built here, so that stateful decoders such as the segmentation plugin and
 * the DBus plugin see the same state in every export. Running the lifecycle
 * once also keeps the state identical for every filter file of a
 * -multifilter export.
 *
 * Does nothing when no viewer or decoder plugin is enabled. */
void runPluginLifecycle(QDltFile &file, QDltPluginManager &pluginManager);

#endif // PLUGINLIFECYCLE_H
