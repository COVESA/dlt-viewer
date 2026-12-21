#include "dltfileexporter.h"
#include "qdltmsg.h"
#include "pluginlifecycle.h"

#include <ctime>
#include <cstddef>
#include <qdltfilterlist.h>
#include <qdltfile.h>
#include <qdltplugin.h>
#include <qdltpluginmanager.h>

#include <QFile>
#include <QDebug>
#include <QFileInfo>
#include <QDir>
#include <stdexcept>

namespace {

struct RawMessage {
    QDltMsg msg;
    QByteArray buf;
    bool parsed{false};
};

std::optional<RawMessage> getMessage(QDltFile& file, int index) {
    RawMessage result;

    /* Parse the message with the same code path as the text exports
     * (QDltFile::getMsgNoCache(), including its DLTv2 fallback), so that both
     * exports select the same messages. */
    if(file.getMsgNoCache(index, result.msg, result.buf))
    {
        result.parsed = true;
        return result;
    }

    /* The message could not be parsed. Keep the raw bytes, so that an export
     * without filters still writes the message unchanged. */
    result.buf = file.getMsg(index);
    if(result.buf.isEmpty())
    {
        qDebug() << "Message buffer empty in for msg with index" << index;
        return std::nullopt;
    }

    /* Best effort parse: the header fields are still needed for the timestamp
     * of the split output files. */
    result.msg.setMsg(result.buf);
    result.msg.setIndex(index);

    return result;
}

class SimpleWriter {
public:
    SimpleWriter(const QString& outputPath) {
        m_output.setFileName(outputPath);
        if (!m_output.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            qDebug() << "Couldn't open output file: " << m_output.fileName();
            throw std::runtime_error("File couldn't be opened for writing");
        }
    }

    void write(const QByteArray& buf, const time_t&) {
        m_output.write(buf);
    }

private:
    QFile m_output;
};

class SplitWriter {
public:
    SplitWriter(const QString& basePath, std::size_t maxOutputSize)
      : m_basePath(basePath), m_bytesWritten{maxOutputSize}, m_maxOutputSize{maxOutputSize} {}

    ~SplitWriter() {
        if (m_output.isOpen()) {
            // rename very last file
            m_output.rename(nextFileName());
        }
    }

    void write(const QByteArray& buf, const time_t& ts) {
        if (m_bytesWritten >= m_maxOutputSize) {
            if (m_output.isOpen()) {
                m_output.rename(nextFileName());
                m_output.close();
            }

            m_output.setFileName(m_basePath + "_tmp.dlt");
            if (!m_output.open(QIODevice::WriteOnly)) {
                qDebug() << "Couldn't open output file: " << m_output.fileName();
                throw std::runtime_error("File couldn't be opened for writing");
            }
            m_bytesWritten = 0;
            ++m_fileCounter;
            m_timestampBegin = formatTimestamp(ts);
        }
        m_output.write(buf);
        m_bytesWritten += buf.size();
        m_timestampEnd = formatTimestamp(ts);
    }
private:
    QFile m_output;
    QString m_basePath;
    std::size_t m_bytesWritten;
    std::size_t m_fileCounter{0};
    std::size_t m_maxOutputSize;

    QString m_timestampBegin;
    QString m_timestampEnd;

    QString nextFileName() {
        return m_basePath + "_" + m_timestampBegin + "-" + m_timestampEnd + "_" +
               QString::number(m_fileCounter) + ".dlt";
    }

    QString formatTimestamp(const time_t& timestamp) {
        char strtime[256];
        struct tm *timeTm;
        timeTm = localtime(&timestamp);
        if(timeTm)
            strftime(strtime, 256, "%Y-%m-%d_%H-%M-%S", timeTm);
        return QString(strtime);
    }
};

template <typename Writer>
void processMessages(QDltFile& m_input, QDltFilterList& filterList, Writer& writer,
                     QDltPluginManager* pluginManager) {
    /* The viewer plugin lifecycle (initFileStart/initMsg/initMsgDecoded/
     * initFileFinish) is run once for the whole file before the exports, see
     * runPluginLifecycle(). Only the decoder snapshot is needed here. */
    const QList<QDltPlugin*> decoderPlugins =
        pluginManager ? pluginManager->getDecoderPlugins() : QList<QDltPlugin*>();
    const bool decodeForFilter = !filterList.isEmpty() && !decoderPlugins.isEmpty();

    for (int i = 0; i < m_input.size(); ++i) {
        auto res = getMessage(m_input, i);
        if (!res) {
            continue;
        }
        auto [msg, buf, parsed] = *res;

        if (!filterList.isEmpty()) {
            /* A message that cannot be parsed cannot be matched against the
             * filters. The text exports skip such messages as well. */
            if (!parsed)
                continue;

            /* Filters are defined on the decoded message text, as in the GUI
             * and the text exports. Decode a copy for the filter check so
             * that a raw DLT export selects the same messages, while the
             * exported bytes stay untouched. */
            QDltMsg filterMsg = msg;
            if (decodeForFilter)
                pluginManager->decodeMsgUsingPlugins(decoderPlugins, filterMsg,
                                                     kDecodeNotTriggeredByUser);

            if (!filterList.checkFilter(filterMsg))
                continue;
        }

        /* Apply the replacement rules of the filter list of this export only.
         * QDltFile holds the union of all loaded filter files, so with
         * -multifilter every output file was rewritten with the rules of the
         * other filter files as well. */
        bool isApplied = filterList.applyRegExStringMsg(msg);
        if(isApplied) msg.getMsg(buf,true);
        writer.write(buf, msg.getTime());
    }
}
}

DltFileExporter::DltFileExporter(QDltFile& input) : m_input(input) {}

void DltFileExporter::setFilterList(const QStringList& filterList, bool splitByFilter)
{
    m_filters = filterList;
    m_splitByFilter = splitByFilter;
}

void DltFileExporter::setMaxOutputSize(std::size_t sz)
{
    m_maxOutputSize = sz;
}

void DltFileExporter::setPluginManager(QDltPluginManager* pluginManager)
{
    m_pluginManager = pluginManager;
}

void DltFileExporter::exportMessages(const QString& outputName)
{
    if (m_splitByFilter) {
        const QFileInfo outputInfo(outputName);
        const auto outputDir = outputInfo.absolutePath() + "/" + outputInfo.baseName();
        if (!QDir(outputDir).exists() && !QDir().mkpath(outputDir)) {
            qDebug() << "Couldn't create output directory: " << outputDir;
            return;
        }
        for (const auto& filterFilepath : m_filters) {
            QDltFilterList filterList;
            if(!filterList.LoadFilter(filterFilepath, true)) {
                qDebug() << "Export: Open filter file " << filterFilepath << " failed!"
                         << filterList.getLastLoadError();
                continue;
            }

            const QFileInfo filterInfo(filterFilepath);
            if (m_maxOutputSize) {
                SplitWriter writer(outputDir + "/" + filterInfo.baseName(), *m_maxOutputSize);
                processMessages(m_input, filterList, writer, m_pluginManager);
            } else {
                SimpleWriter writer(outputDir + "/" + filterInfo.baseName() + ".dlt");
                processMessages(m_input, filterList, writer, m_pluginManager);
            }
        }
    } else {
        QDltFilterList filterList;
        for (const auto& filterFilepath : m_filters) {
            if(!filterList.LoadFilter(filterFilepath, false)) {
                qDebug() << "Export: Open filter file " << filterFilepath << " failed!"
                         << filterList.getLastLoadError();
            }
        }

        const QFileInfo info(outputName);
        if (m_maxOutputSize) {
            SplitWriter writer(info.absolutePath() + "/" + info.baseName(), *m_maxOutputSize);
            processMessages(m_input, filterList, writer, m_pluginManager);
        } else {
            SimpleWriter writer(outputName);
            processMessages(m_input, filterList, writer, m_pluginManager);
        }
    }
}
