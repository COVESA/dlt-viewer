#include <gtest/gtest.h>

#include <QByteArray>
#include <QFile>
#include <QTemporaryDir>

#include "qdltfilter.h"
#include "qdltfilterlist.h"
#include "qdltmsg.h"

namespace {

QByteArray verboseMessage(const QString &text)
{
    QDltMsg msg;
    msg.setEcuid("ECU1");
    msg.setApid("APP1");
    msg.setCtid("CTX1");
    msg.setType(QDltMsg::DltTypeLog);
    msg.setSubtype(QDltMsg::DltLogInfo);
    msg.setMode(QDltMsg::DltModeVerbose);
    msg.setEndianness(QDlt::DltEndiannessLittleEndian);

    QDltArgument arg;
    arg.setValue(text, true);
    msg.addArgument(arg);
    msg.setNumberOfArguments(msg.sizeArguments());

    QByteArray buf;
    msg.getMsg(buf, true);
    return buf;
}

/* storage header: pattern[4] seconds[4] microseconds[4] ecu[4]
 * standard header: htyp mcnt len[2]
 * extended header: msin noar apid[4] ctid[4]
 * payload: message id[4] + data */
QByteArray nonVerboseMessage(int payloadDataSize)
{
    const int payloadSize = 4 + payloadDataSize;
    const quint16 len = static_cast<quint16>(4 + 10 + payloadSize);

    QByteArray buf;
    buf.append("DLT\x01", 4);
    buf.append(4, '\0'); // seconds
    buf.append(4, '\0'); // microseconds
    buf.append("ECU1", 4);

    buf.append(static_cast<char>(0x20 | 0x01)); // version 1 + extended header
    buf.append(static_cast<char>(0));           // message counter
    // QDltMsg::setMsg() reads len through DLT_SWAP_16(), so store it swapped
    buf.append(static_cast<char>((len >> 8) & 0xff));
    buf.append(static_cast<char>(len & 0xff));

    // msin: message type log (0) << 1 | message type info info (4) << 4
    buf.append(static_cast<char>((0 << 1) | (4 << 4)));
    buf.append(static_cast<char>(0)); // number of arguments
    buf.append("APP2", 4);
    buf.append("CTX2", 4);

    buf.append(4, '\0'); // message id
    buf.append(payloadDataSize, 'R');

    return buf;
}

QString filterFileContent(const QString &regexpTags, const QString &payloadText,
                          bool enablePayload = true, const QString &type = QString("0"),
                          bool enableRegexSearchReplace = false,
                          const QString &regexSearch = QString(),
                          const QString &regexReplace = QString(),
                          bool enableFilter = true)
{
    return QString(R"(<?xml version="1.0" encoding="UTF-8"?>
<dltfilter>
    <filter>
        <type>%1</type>
        <name>Test</name>
        <ecuid></ecuid>
        <applicationid></applicationid>
        <contextid></contextid>
        <headertext></headertext>
        <payloadtext>%2</payloadtext>
        <regex_search>%6</regex_search>
        <regex_replace>%7</regex_replace>
        %3
        <enablefilter>%8</enablefilter>
        <enableecuid>0</enableecuid>
        <enableapplicationid>0</enableapplicationid>
        <enablecontextid>0</enablecontextid>
        <enableheadertext>0</enableheadertext>
        <enablepayloadtext>%4</enablepayloadtext>
        <enablectrlmsgs>0</enablectrlmsgs>
        <enableLogLevelMax>0</enableLogLevelMax>
        <enableLogLevelMin>0</enableLogLevelMin>
        <enableMarker>0</enableMarker>
        <enableMessageId>0</enableMessageId>
        <enableRegexSearchReplace>%5</enableRegexSearchReplace>
        <filterColour>#000000</filterColour>
        <logLevelMax>6</logLevelMax>
        <logLevelMin>0</logLevelMin>
        <messageIdMax>0</messageIdMax>
        <messageIdMin>0</messageIdMin>
    </filter>
</dltfilter>
)")
        .arg(type, payloadText, regexpTags, enablePayload ? QString("1") : QString("0"),
             enableRegexSearchReplace ? QString("1") : QString("0"), regexSearch, regexReplace,
             enableFilter ? QString("1") : QString("0"));
}

QString writeFilterFile(const QString &path, const QString &content)
{
    QFile file(path);
    EXPECT_TRUE(file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text));
    file.write(content.toUtf8());
    file.close();
    return path;
}

QDltMsg parsedMessage(const QByteArray &buf)
{
    QDltMsg msg;
    EXPECT_TRUE(msg.setMsg(buf));
    return msg;
}

const QString payloadRegexpTags =
    "<enableregexp_Appid>0</enableregexp_Appid>"
    "<enableregexp_Context>0</enableregexp_Context>"
    "<enableregexp_Header>0</enableregexp_Header>"
    "<enableregexp_Payload>1</enableregexp_Payload>";

} // namespace

/* clear() has to reset every flag. A filter element that does not mention
 * <enableMessageId> must not inherit the switch of the element before it. */
TEST(QDltFilter, ClearResetsMessageIdSwitch)
{
    QDltFilter filter;
    filter.enableMessageId = true;
    filter.messageIdMin = 7;
    filter.messageIdMax = 9;

    filter.clear();

    EXPECT_FALSE(filter.enableMessageId);
    EXPECT_EQ(filter.messageIdMin, 0u);
    EXPECT_EQ(filter.messageIdMax, 0u);
}

/* LoadFilter() reuses one QDltFilter object for all <filter> elements of a
 * file, so a second element without the message id switch keeps the messages
 * even when the first element enabled it. */
TEST(QDltFilterList, FilterWithoutMessageIdKeepsMessages)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString path = writeFilterFile(dir.filePath("messageid.dlf"),
        QString(R"(<?xml version="1.0" encoding="UTF-8"?>
<dltfilter>
    <filter>
        <type>0</type>
        <name>first</name>
        <applicationid>APP2</applicationid>
        <enableapplicationid>1</enableapplicationid>
        <enablefilter>1</enablefilter>
        <enableMessageId>1</enableMessageId>
        <messageIdMin>1234</messageIdMin>
    </filter>
    <filter>
        <type>0</type>
        <name>second</name>
        <applicationid>APP2</applicationid>
        <enableapplicationid>1</enableapplicationid>
        <enablefilter>1</enablefilter>
    </filter>
</dltfilter>
)"));

    QDltFilterList list;
    ASSERT_TRUE(list.LoadFilter(path, true));
    ASSERT_EQ(list.filters.size(), 2);
    EXPECT_FALSE(list.filters[1]->enableMessageId);

    QDltMsg msg = parsedMessage(nonVerboseMessage(8));
    EXPECT_TRUE(list.checkFilter(msg));
}

TEST(QDltFilterList, LoadFilterCompilesPayloadRegexp)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString path = writeFilterFile(dir.filePath("regex.dlf"),
                                         filterFileContent(payloadRegexpTags, "Hello.*World"));

    QDltFilterList list;
    ASSERT_TRUE(list.LoadFilter(path, true));
    EXPECT_TRUE(list.getLastLoadError().isEmpty());

    QDltMsg hello = parsedMessage(verboseMessage("Hello World"));
    QDltMsg bye = parsedMessage(verboseMessage("Goodbye World"));

    EXPECT_TRUE(list.checkFilter(hello));
    EXPECT_FALSE(list.checkFilter(bye));
}

TEST(QDltFilterList, LoadFilterCompilesLegacyRegexpTag)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString path = writeFilterFile(dir.filePath("legacy.dlf"),
                                         filterFileContent("<enableregexp>1</enableregexp>",
                                                           "Hello.*World"));

    QDltFilterList list;
    ASSERT_TRUE(list.LoadFilter(path, true));

    QDltMsg hello = parsedMessage(verboseMessage("Hello World"));
    QDltMsg bye = parsedMessage(verboseMessage("Goodbye World"));

    EXPECT_TRUE(list.checkFilter(hello));
    EXPECT_FALSE(list.checkFilter(bye));
}

TEST(QDltFilterList, AppendingFiltersKeepsTheLoadedRegexps)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString first = writeFilterFile(dir.filePath("first.dlf"),
                                          filterFileContent(payloadRegexpTags, "Hello"));
    const QString second = writeFilterFile(dir.filePath("second.dlf"),
                                           filterFileContent(payloadRegexpTags, "Other"));

    QDltFilterList list;
    ASSERT_TRUE(list.LoadFilter(first, true));
    ASSERT_TRUE(list.LoadFilter(second, false));

    QDltMsg hello = parsedMessage(verboseMessage("Hello World"));
    QDltMsg other = parsedMessage(verboseMessage("Other World"));
    QDltMsg none = parsedMessage(verboseMessage("Nothing here"));

    EXPECT_TRUE(list.checkFilter(hello));
    EXPECT_TRUE(list.checkFilter(other));
    EXPECT_FALSE(list.checkFilter(none));
}

TEST(QDltFilterList, InvalidEnabledRegexpFailsAndKeepsTheFilterList)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString good = writeFilterFile(dir.filePath("good.dlf"),
                                         filterFileContent(payloadRegexpTags, "Hello"));
    const QString bad = writeFilterFile(dir.filePath("bad.dlf"),
                                        filterFileContent(payloadRegexpTags, "Hello("));

    QDltFilterList list;
    ASSERT_TRUE(list.LoadFilter(good, true));
    EXPECT_FALSE(list.LoadFilter(bad, true));
    EXPECT_FALSE(list.getLastLoadError().isEmpty());

    /* The filter list of the previous file is still in place. */
    QDltMsg hello = parsedMessage(verboseMessage("Hello World"));
    EXPECT_TRUE(list.checkFilter(hello));
}

TEST(QDltFilterList, InvalidDisabledRegexpIsAccepted)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString path = writeFilterFile(
        dir.filePath("disabled.dlf"),
        filterFileContent("<enableregexp_Appid>1</enableregexp_Appid>"
                          "<enableregexp_Payload>0</enableregexp_Payload>",
                          "Hello"));

    QDltFilterList list;
    EXPECT_TRUE(list.LoadFilter(path, true));
    EXPECT_TRUE(list.getLastLoadError().isEmpty());

    QDltMsg hello = parsedMessage(verboseMessage("Hello World"));
    EXPECT_TRUE(list.checkFilter(hello));
}

/* match() only reads the compiled expression of a field whose switch is on.
 * A broken pattern in a field that the filter does not use cannot change the
 * selected messages, so it must neither fail the load nor be reported. */
TEST(QDltFilterList, InvalidRegexpOfUnusedFieldIsAccepted)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString path = writeFilterFile(dir.filePath("unused.dlf"),
        QString(R"(<?xml version="1.0" encoding="UTF-8"?>
<dltfilter>
    <filter>
        <type>0</type>
        <name>unused field</name>
        <applicationid>A(</applicationid>
        <payloadtext>Hello</payloadtext>
        <enableregexp_Appid>1</enableregexp_Appid>
        <enableregexp_Payload>1</enableregexp_Payload>
        <enablefilter>1</enablefilter>
        <enableapplicationid>0</enableapplicationid>
        <enablepayloadtext>1</enablepayloadtext>
    </filter>
</dltfilter>
)"));

    QDltFilterList list;
    EXPECT_TRUE(list.LoadFilter(path, true));
    EXPECT_TRUE(list.getLastLoadError().isEmpty());

    QDltMsg hello = parsedMessage(verboseMessage("Hello World"));
    QDltMsg bye = parsedMessage(verboseMessage("Goodbye World"));
    EXPECT_TRUE(list.checkFilter(hello));
    EXPECT_FALSE(list.checkFilter(bye));
}

/* A disabled filter selects nothing, but the loader has no way to know that
 * the user wants the invalid pattern ignored, so the load still fails: a
 * filter file with a broken pattern is not silently accepted. */
TEST(QDltFilterList, DisabledFilterWithInvalidRegexpFailsTheLoad)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString path = writeFilterFile(
        dir.filePath("disabledfilter.dlf"),
        filterFileContent(payloadRegexpTags, "Hello(", true, QString("0"),
                          false, QString(), QString(), false));

    QDltFilterList list;
    EXPECT_FALSE(list.LoadFilter(path, true));
    EXPECT_FALSE(list.getLastLoadError().isEmpty());
}

/* A disabled filter is left out of the positive list, so a valid pattern of a
 * switched off filter must not select messages. */
TEST(QDltFilterList, DisabledFilterDoesNotSelectMessages)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString path = writeFilterFile(
        dir.filePath("disabledvalid.dlf"),
        filterFileContent(payloadRegexpTags, "Hello", true, QString("0"),
                          false, QString(), QString(), false));

    QDltFilterList list;
    ASSERT_TRUE(list.LoadFilter(path, true));

    QDltMsg hello = parsedMessage(verboseMessage("Hello World"));
    QDltMsg bye = parsedMessage(verboseMessage("Goodbye World"));
    EXPECT_TRUE(list.checkFilter(hello));
    EXPECT_TRUE(list.checkFilter(bye));
}

/* The payload switch is off, so match() never reads the payload expression and
 * a broken payload pattern must neither fail the load nor be reported. */
TEST(QDltFilterList, InvalidPayloadRegexpOfDisabledPayloadFieldIsAccepted)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString path = writeFilterFile(
        dir.filePath("disabledpayload.dlf"),
        filterFileContent(payloadRegexpTags, "Hello(", false));

    QDltFilterList list;
    EXPECT_TRUE(list.LoadFilter(path, true));
    EXPECT_TRUE(list.getLastLoadError().isEmpty());

    /* The payload condition is off, so the enabled filter matches everything. */
    QDltMsg hello = parsedMessage(verboseMessage("Hello World"));
    QDltMsg bye = parsedMessage(verboseMessage("Goodbye World"));
    EXPECT_TRUE(list.checkFilter(hello));
    EXPECT_TRUE(list.checkFilter(bye));
}

/* A negative filter with a broken pattern would drop every message, which is
 * the mirror image of the positive case and just as wrong. The load has to
 * fail for both filter types. */
TEST(QDltFilterList, InvalidRegexpOfNegativeFilterFailsTheLoad)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString path = writeFilterFile(
        dir.filePath("negative.dlf"),
        filterFileContent(payloadRegexpTags, "Hello(", true, QString("1")));

    QDltFilterList list;
    EXPECT_FALSE(list.LoadFilter(path, true));
    EXPECT_FALSE(list.getLastLoadError().isEmpty());
}

/* The GUI validates the dialog input and reports invalid filters after a
 * project load. Both use the same double gate as match(), so a pattern of a
 * field whose switch is off is neither reported nor rejected. */
TEST(QDltFilter, RegexpErrorIgnoresFieldsThatMatchDoesNotUse)
{
    QDltFilter filter;
    filter.enableFilter = true;
    filter.apid = "A(";
    filter.enableRegexp_Appid = true;
    filter.payload = "Hello(";
    filter.enableRegexp_Payload = true;

    /* Both regexp switches are on, but neither field switch is: match() never
     * reads the expressions, so compileRegexps() does not compile them and
     * regexpError() has nothing to report. */
    EXPECT_TRUE(filter.compileRegexps());
    EXPECT_TRUE(filter.regexpError().isEmpty());

    filter.enableApid = true;
    EXPECT_FALSE(filter.compileRegexps());
    EXPECT_TRUE(filter.regexpError().contains("application id"));

    /* A field switch alone is not enough either: without the regexp switch
     * match() compares the text literally. */
    filter.enableApid = false;
    filter.enablePayload = true;
    filter.enableRegexp_Payload = false;
    EXPECT_TRUE(filter.compileRegexps());
    EXPECT_TRUE(filter.regexpError().isEmpty());

    filter.enableRegexp_Payload = true;
    EXPECT_FALSE(filter.compileRegexps());
    EXPECT_TRUE(filter.regexpError().contains("payload"));
}

TEST(QDltFilterList, ReplacementIsOnlyReportedWhenTheTextChanged)
{
    QDltMsg matching = parsedMessage(verboseMessage("Hello World"));
    QDltMsg untouched = parsedMessage(verboseMessage("Hello World"));
    QDltMsg nonVerbose = parsedMessage(nonVerboseMessage(8));
    ASSERT_EQ(nonVerbose.getMode(), QDltMsg::DltModeNonVerbose);
    ASSERT_EQ(nonVerbose.getNumberOfArguments(), 0);

    auto *filter = new QDltFilter();
    filter->type = QDltFilter::positive;
    filter->enableFilter = true;
    filter->enableEcuid = true;
    filter->ecuid = "ECU1";
    filter->enableRegexSearchReplace = true;
    filter->regex_search = "Hello";
    filter->regex_replace = "Goodbye";

    QDltFilterList list;
    list.addFilter(filter);
    list.updateSortedFilter();

    EXPECT_TRUE(list.applyRegExStringMsg(matching));

    filter->regex_search = "no match in the payload";
    EXPECT_FALSE(list.applyRegExStringMsg(untouched));

    /* A non verbose message has no arguments, so nothing can be replaced and
     * the caller must not re-serialise the message. */
    EXPECT_FALSE(list.applyRegExStringMsg(nonVerbose));
}
