#include <gtest/gtest.h>

#include <QByteArray>
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>

#include <vector>

#include "dlt_protocol.h"
#include "dltfileexporter.h"
#include "pluginlifecycle.h"
#include "qdltfile.h"
#include "qdltfilter.h"
#include "qdltfilterlist.h"
#include "qdltmsg.h"
#include "qdltplugin.h"
#include "qdltpluginmanager.h"

/* Regression tests for the raw DLT export of dlt-commander.
 *
 * A payload regexp has to select the same messages in a text export and in a
 * raw DLT export, and a raw export without a matching replacement rule has to
 * write the input message unchanged. These tests drive DltFileExporter, the
 * code path that those bugs lived in. */

namespace {

/* DLT v1 storage header + standard header + extra header + extended header,
 * matching the layouts that QDltMsg::setMsg() reads. */
constexpr quint8 kHtyp =
    DLT_HTYP_PROTOCOL_VERSION1 | DLT_HTYP_UEH | DLT_HTYP_WEID | DLT_HTYP_WSID | DLT_HTYP_WTMS;

void appendStorageHeader(QByteArray &out, quint32 seconds, quint32 usec, const QByteArray &ecu)
{
    out.append("DLT\x01", 4);
    out.append(reinterpret_cast<const char *>(&seconds), 4);
    out.append(reinterpret_cast<const char *>(&usec), 4);
    out.append(ecu.leftJustified(4, '\0', true));
}

void appendU16Be(QByteArray &out, quint16 value)
{
    out.append(static_cast<char>((value >> 8) & 0xff));
    out.append(static_cast<char>(value & 0xff));
}

void appendU32Be(QByteArray &out, quint32 value)
{
    out.append(static_cast<char>((value >> 24) & 0xff));
    out.append(static_cast<char>((value >> 16) & 0xff));
    out.append(static_cast<char>((value >> 8) & 0xff));
    out.append(static_cast<char>(value & 0xff));
}

void appendStringArgument(QByteArray &out, const QString &text)
{
    const QByteArray raw = text.toUtf8() + '\0';
    const quint32 typeInfo = DLT_TYPE_INFO_STRG | DLT_SCOD_UTF8;
    out.append(reinterpret_cast<const char *>(&typeInfo), 4);
    out.append(static_cast<char>(raw.size() & 0xff));
    out.append(static_cast<char>((raw.size() >> 8) & 0xff));
    out.append(raw);
}

/* DLT v1 message with the extra and the extended header, so that both the ECU
 * id and the APID/CTID comparison of a filter have something to match. */
QByteArray dltV1Message(quint32 seconds, quint32 usec, quint8 msin, quint8 noar,
                        const QByteArray &apid, const QByteArray &ctid,
                        const QByteArray &payload, const QByteArray &ecu = "ECU1")
{
    QByteArray out;
    appendStorageHeader(out, seconds, usec, ecu);

    /* Standard header (4) + extra header (ECU 4 + session 4 + timestamp 4)
     * + extended header (msin 1 + noar 1 + apid 4 + ctid 4). */
    const quint16 length = static_cast<quint16>(4 + 12 + 10 + payload.size());
    out.append(static_cast<char>(kHtyp));
    out.append('\0');                    // message counter
    appendU16Be(out, length);
    out.append(ecu.leftJustified(4, '\0', true));   // with ECU id
    appendU32Be(out, 1001);                         // with session id
    appendU32Be(out, 1000);                         // with timestamp
    out.append(static_cast<char>(msin));            // extended header
    out.append(static_cast<char>(noar));
    out.append(apid.leftJustified(4, '\0', true));
    out.append(ctid.leftJustified(4, '\0', true));
    out.append(payload);
    return out;
}

QByteArray verboseMessage(quint32 seconds, const QString &text)
{
    constexpr quint8 msin = 0x01 | (0 << 1) | (4 << 4);  // verbose log info
    QByteArray payload;
    appendStringArgument(payload, text);
    return dltV1Message(seconds, 1, msin, 1, "APP1", "CTX1", payload);
}

/* Non verbose message: the payload starts with the message id and carries the
 * undecoded data bytes. It has no arguments, which is why a re-serialisation
 * through QDltMsg::getMsg() would drop the payload. */
QByteArray nonVerboseMessage(quint32 seconds, quint32 messageId,
                            const QByteArray &data = QByteArray(8, '\0'))
{
    constexpr quint8 msin = 0x00 | (0 << 1) | (4 << 4);  // non verbose log info
    QByteArray payload;
    payload.append(static_cast<char>(messageId & 0xff));
    payload.append(static_cast<char>((messageId >> 8) & 0xff));
    payload.append(static_cast<char>((messageId >> 16) & 0xff));
    payload.append(static_cast<char>((messageId >> 24) & 0xff));
    payload.append(data);
    return dltV1Message(seconds, 1, msin, 0, "APP1", "CON1", payload);
}

/* DLT v2 storage header and message header as QDltMsg::setMsg() reads them. */
QByteArray dltV2Message(quint32 seconds, const QString &text)
{
    QByteArray out;
    const quint32 nanoseconds = 1000;
    out.append("DLT\x02", 4);
    out.append(reinterpret_cast<const char *>(&nanoseconds), 4);
    for (int byte = 0; byte < 5; ++byte)
        out.append(static_cast<char>((seconds >> (8 * byte)) & 0xff));
    out.append(static_cast<char>(4));
    out.append("ECU1");

    QByteArray payload;
    appendStringArgument(payload, text);

    QByteArray header;
    const quint32 htyp2 = 0x40 | 0x08 | 0x04 | 0x10;  // version 2 + appctx + ecu + session
    header.append(reinterpret_cast<const char *>(&htyp2), 4);
    header.append('\0');                    // message counter
    appendU16Be(header, static_cast<quint16>(0));  // length, patched below
    header.append(static_cast<char>(0x01 | (0 << 1) | (4 << 4)));  // verbose log info
    header.append(static_cast<char>(1));    // number of arguments
    const quint32 timestamp = 0x80000000u;  // UTC nanosecond part
    header.append(reinterpret_cast<const char *>(&timestamp), 4);
    for (int byte = 4; byte >= 0; --byte)
        header.append(static_cast<char>((seconds >> (8 * byte)) & 0xff));
    header.append(static_cast<char>(4));
    header.append("ECU1");
    header.append(static_cast<char>(4));
    header.append("APP1");
    header.append(static_cast<char>(4));
    header.append("CTX1");
    appendU32Be(header, 1001);              // session id

    QByteArray message = header + payload;
    const quint16 length = static_cast<quint16>(message.size());
    message[5] = static_cast<char>((length >> 8) & 0xff);
    message[6] = static_cast<char>(length & 0xff);
    out.append(message);
    return out;
}

QString filterFile(const QString &path, const QString &filterBody)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return QString();
    file.write(QString(R"(<?xml version="1.0" encoding="UTF-8"?>
<dltfilter>
    <filter>
%1
        <!-- Keep the uninitialised message id flag of older builds out of the test. -->
        <enableMessageId>0</enableMessageId>
        <messageIdMin>0</messageIdMin>
        <messageIdMax>0</messageIdMax>
    </filter>
</dltfilter>
)").arg(filterBody).toUtf8());
    file.close();
    return path;
}

/* A payload regexp filter: the switch that enables the pattern and the switch
 * that enables the payload comparison both have to be set. */
QString payloadRegexpFilter(const QString &path, const QString &regexp)
{
    return filterFile(path, QString(R"(        <type>0</type>
        <name>payload regexp</name>
        <payloadtext>%1</payloadtext>
        <enableregexp_Payload>1</enableregexp_Payload>
        <enablepayloadtext>1</enablepayloadtext>
        <enablefilter>1</enablefilter>)").arg(regexp));
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    return file.readAll();
}

bool writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    file.write(data);
    file.close();
    return true;
}

/* Split a DLT file into its messages, so that a test can look at the exported
 * messages without re-reading them through the code under test. */
std::vector<QByteArray> splitMessages(const QByteArray &data)
{
    std::vector<QByteArray> messages;
    int pos = 0;
    while (pos + 4 <= data.size() && data.mid(pos, 3) == "DLT")
    {
        const quint8 storageVersion = static_cast<quint8>(data.at(pos + 3));
        int storageLength = 16;
        if (storageVersion == 2)
            storageLength = 14 + static_cast<quint8>(data.at(pos + 13));
        else if (storageVersion != 1)
            break;

        if (pos + storageLength + 7 > data.size())
            break;

        const quint8 htyp = static_cast<quint8>(data.at(pos + storageLength));
        const int lengthOffset = ((htyp & 0xe0) >> 5) == 2 ? 5 : 2;
        const quint16 length = static_cast<quint16>(
            (static_cast<quint8>(data.at(pos + storageLength + lengthOffset)) << 8) |
            static_cast<quint8>(data.at(pos + storageLength + lengthOffset + 1)));
        const int total = storageLength + length;
        if (length == 0 || pos + total > data.size())
            break;

        messages.push_back(data.mid(pos, total));
        pos += total;
    }
    return messages;
}

/* Payload bytes of a DLT v1 message, i.e. everything after the headers. */
QByteArray payloadOf(const QByteArray &message)
{
    if (message.size() < 16)
        return QByteArray();
    const quint8 htyp = static_cast<quint8>(message.at(16));
    int offset = 16 + 4;
    if (htyp & DLT_HTYP_WEID)
        offset += 4;
    if (htyp & DLT_HTYP_WSID)
        offset += 4;
    if (htyp & DLT_HTYP_WTMS)
        offset += 4;
    if (htyp & DLT_HTYP_UEH)
        offset += 10;
    if (offset >= message.size())
        return QByteArray();
    return message.mid(offset);
}

/* dlt-commander loads the plugins from the plugins directory next to its
 * executable. The test binary is placed in the same directory, so the same
 * lookup finds the real plugins. */
QDltPlugin *findNonVerbosePlugin(QDltPluginManager &pluginManager)
{
    QDltPlugin *plugin = pluginManager.findPlugin("Non Verbose Mode Plugin");
    if (!plugin || !plugin->isDecoder())
        return nullptr;

    plugin->setMode(QDltPlugin::ModeEnable);
    return plugin;
}

QString fibexPath()
{
    return QString(TEST_SOURCE_DIR) +
           "/plugin/examples/nonverboseplugin_configuration.xml";
}

class DltFileExporterTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        ASSERT_TRUE(m_dir.isValid());
    }

    QString path(const QString &name) const { return m_dir.filePath(name); }

    /* Write the fixture, index it and export it with the given filter file. */
    std::vector<QByteArray> exportMessages(const QByteArray &input,
                                           const QString &filter,
                                           QDltPluginManager *pluginManager = nullptr)
    {
        const QString inputPath = path("input.dlt");
        const QString outputPath = path("output.dlt");
        EXPECT_TRUE(writeFile(inputPath, input));

        QDltFile file;
        EXPECT_TRUE(file.open(inputPath));
        EXPECT_TRUE(file.createIndex());
        if (pluginManager)
            runPluginLifecycle(file, *pluginManager);

        DltFileExporter exporter(file);
        exporter.setFilterList(QStringList{filter}, false);
        if (pluginManager)
            exporter.setPluginManager(pluginManager);
        exporter.exportMessages(outputPath);

        return splitMessages(readFile(outputPath));
    }

    QTemporaryDir m_dir;
};

} // namespace

/* A payload regexp that only matches the decoded text of a non verbose
 * message: the raw export has to decode a copy for the filter decision and
 * still write the original (undecoded) message bytes. */
TEST_F(DltFileExporterTest, NonVerboseFilterSelectsDecodedTextInRawExport)
{
    QDltPluginManager pluginManager;
    pluginManager.loadPlugins(QString());
    QDltPlugin *plugin = findNonVerbosePlugin(pluginManager);
    ASSERT_NE(plugin, nullptr) << "The non verbose plugin has to be built and loadable";
    ASSERT_TRUE(plugin->isCommand());
    ASSERT_TRUE(plugin->command("fibex_path", QList<QString>{fibexPath()}));
    ASSERT_TRUE(plugin->loadConfig(QString()));

    /* FIBEX frame ID_11 is "Buffer near limit. Free size:". The string exists
     * only after the plugin decoded the message. */
    const QByteArray input = nonVerboseMessage(1700000010, 11) +
                             nonVerboseMessage(1700000011, 12);
    const QString filter = payloadRegexpFilter(path("filter.dlf"), "Buffer near limit");

    const std::vector<QByteArray> exported = exportMessages(input, filter, &pluginManager);

    ASSERT_EQ(exported.size(), 1u) << "The decoded payload text has to select the message";
    const std::vector<QByteArray> source = splitMessages(input);
    ASSERT_EQ(source.size(), 2u);
    EXPECT_EQ(exported.front(), source.front())
        << "A raw export has to write the input message byte for byte";
}

/* The same regexp has to select the same message in a text export, which is
 * the export that always decoded. */
TEST_F(DltFileExporterTest, NonVerboseFilterSelectsTheSameMessageAsTextExport)
{
    QDltPluginManager pluginManager;
    pluginManager.loadPlugins(QString());
    QDltPlugin *plugin = findNonVerbosePlugin(pluginManager);
    ASSERT_NE(plugin, nullptr);
    ASSERT_TRUE(plugin->command("fibex_path", QList<QString>{fibexPath()}));
    ASSERT_TRUE(plugin->loadConfig(QString()));

    const QByteArray input = nonVerboseMessage(1700000010, 11) +
                             nonVerboseMessage(1700000011, 12);
    const QString filter = payloadRegexpFilter(path("filter.dlf"), "Buffer near limit");

    ASSERT_TRUE(writeFile(path("input.dlt"), input));
    QDltFile file;
    ASSERT_TRUE(file.open(path("input.dlt")));
    ASSERT_TRUE(file.createIndex());
    runPluginLifecycle(file, pluginManager);

    QDltFilterList filterList;
    ASSERT_TRUE(filterList.LoadFilter(filter, true));

    int textMatches = 0;
    for (int index = 0; index < file.size(); ++index)
    {
        QDltMsg msg;
        ASSERT_TRUE(file.getMsgNoCache(index, msg));
        pluginManager.decodeMsgUsingPlugins(pluginManager.getDecoderPlugins(), msg,
                                            kDecodeNotTriggeredByUser);
        if (filterList.checkFilter(msg))
            ++textMatches;
    }

    const std::vector<QByteArray> exported =
        exportMessages(input, filter, &pluginManager);

    EXPECT_EQ(textMatches, 1);
    EXPECT_EQ(static_cast<int>(exported.size()), textMatches);
}

/* DLT v2 messages have to be parsed by the default QDltFile path, so that a
 * raw export can select them at all. */
TEST_F(DltFileExporterTest, DltV2MessagesAreExportedByDefault)
{
    const QByteArray input = dltV2Message(1700000020, "V2 Alpha message") +
                             dltV2Message(1700000021, "V2 Beta message") +
                             dltV2Message(1700000022, "V2 Gamma message");
    const QString filter = payloadRegexpFilter(path("filter.dlf"), "V2 (Alpha|Gamma)");

    const std::vector<QByteArray> exported = exportMessages(input, filter);

    ASSERT_EQ(exported.size(), 2u) << "The payload regexp has to select the DLTv2 messages";
    const std::vector<QByteArray> source = splitMessages(input);
    ASSERT_EQ(source.size(), 3u);
    EXPECT_EQ(exported[0], source[0]);
    EXPECT_EQ(exported[1], source[2]);
}

/* Without DLTv2 support QDltMsg::setMsg() takes the DLTv1 branch. It returns
 * true for a DLTv2 message, but reads the DLTv2 header as a DLTv1 header, so
 * the APID/CTID and the payload stay empty. Such a message can never match a
 * payload regexp, which is why the raw export selected no DLTv2 message before
 * QDltFile enabled DLTv2 support by default. */
TEST(DltV2Message, ParsingWithoutSupportYieldsAnEmptyPayload)
{
    const QByteArray input = dltV2Message(1700000020, "V2 Alpha message");

    QDltMsg withoutSupport;
    EXPECT_TRUE(withoutSupport.setMsg(input, true, false))
        << "The DLTv1 branch does not reject the message, it misreads it";
    EXPECT_TRUE(withoutSupport.getApid().isEmpty());
    EXPECT_TRUE(withoutSupport.getCtid().isEmpty());
    EXPECT_TRUE(withoutSupport.getPayload().isEmpty());

    QDltMsg withSupport;
    ASSERT_TRUE(withSupport.setMsg(input, true, true));
    EXPECT_EQ(withSupport.getVersionNumber(), static_cast<quint8>(2));
    EXPECT_EQ(withSupport.getMode(), QDltMsg::DltModeVerbose);
    EXPECT_EQ(withSupport.getApid(), QString("APP1"));
    EXPECT_FALSE(withSupport.getPayload().isEmpty());

    /* A DLTv1 message keeps working with either flag. */
    const QByteArray verboseMessageBytes = verboseMessage(1700000010, "text");
    QDltMsg verboseWithoutSupport;
    EXPECT_TRUE(verboseWithoutSupport.setMsg(verboseMessageBytes, true, false));
    EXPECT_FALSE(verboseWithoutSupport.getPayload().isEmpty());
    QDltMsg verboseWithSupport;
    EXPECT_TRUE(verboseWithSupport.setMsg(verboseMessageBytes, true, true));
    EXPECT_EQ(verboseWithSupport.getVersionNumber(), static_cast<quint8>(1));
}

/* A replacement rule that does not match must not re-serialise the message:
 * QDltMsg::getMsg() rebuilds the payload from the arguments, so a non verbose
 * message without arguments would lose its payload. */
TEST_F(DltFileExporterTest, NoOpReplacementKeepsTheNonVerbosePayload)
{
    const QByteArray message = nonVerboseMessage(1700000010, 11, QByteArray("PAYLOAD!"));
    const QString filter = filterFile(path("filter.dlf"), R"(        <type>0</type>
        <name>match all, replace nothing</name>
        <ecuid>ECU1</ecuid>
        <enableecuid>1</enableecuid>
        <regex_search>ZZZ_NEVER_MATCHES</regex_search>
        <regex_replace>QQQ</regex_replace>
        <enableRegexSearchReplace>1</enableRegexSearchReplace>
        <enablefilter>1</enablefilter>)");

    const std::vector<QByteArray> exported = exportMessages(message, filter);

    ASSERT_EQ(exported.size(), 1u);
    EXPECT_EQ(exported.front(), message)
        << "A raw export without a matching replacement has to keep the payload";
    EXPECT_EQ(payloadOf(exported.front()), payloadOf(message));
}

/* The filter list reports a replacement only when the text really changed, so
 * the exporter knows whether it has to re-serialise the message. */
TEST(DltFilterList, NoOpReplacementReportsNoChangeForNonVerboseMessage)
{
    const QByteArray input = nonVerboseMessage(1700000010, 11, QByteArray("PAYLOAD!"));
    QDltMsg msg;
    ASSERT_TRUE(msg.setMsg(input));
    ASSERT_EQ(msg.getMode(), QDltMsg::DltModeNonVerbose);
    ASSERT_EQ(msg.getNumberOfArguments(), 0);

    auto *filter = new QDltFilter();
    filter->type = QDltFilter::positive;
    filter->enableFilter = true;
    filter->enableEcuid = true;
    filter->ecuid = "ECU1";
    filter->enableRegexSearchReplace = true;
    filter->regex_search = "ZZZ_NEVER_MATCHES";
    filter->regex_replace = "QQQ";

    QDltFilterList list;
    list.addFilter(filter);
    list.updateSortedFilter();

    QByteArray buffer = input;
    EXPECT_FALSE(list.applyRegExStringMsg(msg))
        << "Nothing can be replaced in a message without arguments";
    EXPECT_EQ(buffer, input);
}

int main(int argc, char *argv[])
{
    QCoreApplication application(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
