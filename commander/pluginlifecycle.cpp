#include "pluginlifecycle.h"

#include <qdltfile.h>
#include <qdltmsg.h>
#include <qdltplugin.h>
#include <qdltpluginmanager.h>

void runPluginLifecycle(QDltFile &file, QDltPluginManager &pluginManager)
{
    /* Snapshot the plugin lists once, as the GUI indexing thread does, to
     * avoid locking the plugin list for every message. */
    const QList<QDltPlugin*> viewerPlugins = pluginManager.getViewerPlugins();
    const QList<QDltPlugin*> decoderPlugins = pluginManager.getDecoderPlugins();

    if (viewerPlugins.isEmpty() && decoderPlugins.isEmpty())
        return;

    for (QDltPlugin *plugin : viewerPlugins)
        plugin->initFileStart(&file);

    for (int i = 0; i < file.size(); ++i) {
        QDltMsg msg;
        if (!file.getMsgNoCache(i, msg))
            continue;

        for (QDltPlugin *plugin : viewerPlugins)
            plugin->initMsg(i, msg);

        pluginManager.decodeMsgUsingPlugins(decoderPlugins, msg, kDecodeNotTriggeredByUser);

        for (QDltPlugin *plugin : viewerPlugins)
            plugin->initMsgDecoded(i, msg);
    }

    for (QDltPlugin *plugin : viewerPlugins)
        plugin->initFileFinish();
}
