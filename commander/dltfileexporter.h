#ifndef DLTFILEEXPORTER_H
#define DLTFILEEXPORTER_H

#include <QString>
#include <QStringList>

#include <optional>

class QDltFile;
class QDltPluginManager;

class DltFileExporter
{
public:
    DltFileExporter(QDltFile& input);

    void setFilterList(const QStringList& filters, bool splitByFilter);
    void setMaxOutputSize(std::size_t sz);

    /* The plugin manager decodes a copy of every message for the filter
     * check. The caller has to run the viewer plugin lifecycle once before
     * exporting, see runPluginLifecycle(). */
    void setPluginManager(QDltPluginManager* pluginManager);

    void exportMessages(const QString& output);

private:
    QDltFile& m_input;
    QStringList m_filters;
    bool m_splitByFilter{false};
    std::optional<std::size_t> m_maxOutputSize;
    QDltPluginManager* m_pluginManager{nullptr};
};

#endif // DLTFILEEXPORTER_H
