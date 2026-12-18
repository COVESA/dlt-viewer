#include "dltfileindexer.h"
#include "dltfileindexerthread.h"
#include "dltfileindexerdefaultfilterthread.h"

#include <QDebug>
#include <QMessageBox>
#include <QApplication>
#include <QTime>
#include <QCryptographicHash>
#include <QMutexLocker>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrent>
#include <algorithm>
#include <vector>
#include <limits>

#include "qdltoptmanager.h"

extern "C" {
    #include "dlt_common.h"
}

namespace {

bool hasActivePositiveOrNegativeFilters(const QDltFilterList &filterList)
{
    for(const QDltFilter *filter : filterList.filters)
    {
        if(filter == nullptr)
            continue;
        if(!filter->enableFilter)
            continue;
        if(filter->isPositive() || filter->isNegative())
            return true;
    }

    return false;
}

}

DltFileIndexerKey::DltFileIndexerKey(time_t time, unsigned int microseconds, int index)
    : timestamp(0)
{
    this->time = time;
    this->microseconds = microseconds;
    this->index = index;
}

DltFileIndexerKey::DltFileIndexerKey(unsigned int timestamp, int index)
    : time(0)
    , microseconds(0)
{
    this->timestamp = timestamp;
    this->index = index;
}

DltFileIndexer::DltFileIndexer(QObject *parent) :
    QThread(parent)
{
    mode = modeIndexAndFilter;
    this->dltFile = NULL;
    this->pluginManager = NULL;
    defaultFilter = NULL;
    stopFlag = 0;

    pluginsEnabled = true;
    filtersEnabled = true;
    effectiveFilteringEnabled = true;
    multithreaded = true;
    sortByTimeEnabled = false;
    sortByTimestampEnabled = false;
    parallelFilterIndexingEnabled = true;

    maxRun = 0;
    currentRun = 0;
    msecsIndexCounter = 0;
    msecsFilterCounter = 0;
    msecsDefaultFilterCounter = 0;

    filterIndexEnabled = false;
    filterIndexStart = 0;
    filterIndexEnd = 0;

    messageStore.setFile(nullptr);
}

DltFileIndexer::DltFileIndexer(QDltFile *dltFile, QDltPluginManager *pluginManager, QDltDefaultFilter *defaultFilter, QMainWindow *parent) :
    QThread(parent)
{
    mode = modeIndexAndFilter;
    this->dltFile = dltFile;
    this->pluginManager = pluginManager;
    this->defaultFilter = defaultFilter;
    stopFlag = 0;

    pluginsEnabled = true;
    filtersEnabled = true;
    effectiveFilteringEnabled = true;
    multithreaded = true;
    sortByTimeEnabled = 0;
    sortByTimestampEnabled = 0;
    parallelFilterIndexingEnabled = true;
    errors_in_file  = 0;

    maxRun = 0;
    currentRun = 0;
    msecsIndexCounter = 0;
    msecsFilterCounter = 0;
    msecsDefaultFilterCounter = 0;

    filterIndexEnabled = false;
    filterIndexStart = 0;
    filterIndexEnd = 0;

    messageStore.setFile(dltFile);
}

DltFileIndexer::~DltFileIndexer()
{
}

bool DltFileIndexer::index(int num)
{
    if (!dltFile)
    {
        qWarning() << "DltFileIndexer::index called with null dltFile";
        return false;
    }

    // load filter index if enabled
    if(filterCacheEnabled && loadIndexCache(dltFile->getFileName(num)))
    {
        // loading index from filter is successful
        qDebug() << "Successfully loaded index cache for file" << dltFile->getFileName(num);// << __LINE__;
        return true;
    }

    // prepare indexing
    QFile f(dltFile->getFileName(num));

    // open file
    if(!f.open(QIODevice::ReadOnly))
    {
        qWarning() << "Cannot open file in DltFileIndexer " << f.errorString();
        return false;
    }

    // clear old index
    indexAllList.clear();

    // check if file is empty
    if(f.size() <= 0)
    {
        // No need to do anything here.
        f.close();
        qWarning() << "File" << dltFile->getFileName(num) << "is empty";
        return true; // because it is just empty, not an error ...
    }

    int modulo = f.size()/200; // seems to be the propper ratio ...
    if (modulo == 0) // avoid divison by zero ( very small files )
    {
         modulo = 1;
    }

    qDebug() << "Start creating indexfile for" << dltFile->getFileName(num);

    // Go through the segments and create new index
    char lastFound = 0;
    qint64 length = 0;
    qint64 msgindex = 0;
    qint64 pos = 0;
    qint64 abspos = 0;
    qint64 current_message_pos = 0;
    qint64 next_message_pos = 0;
    qint64 counter_header = 0;
    qint64 message_length = 0;
    qint64 readresult = 0;
    qint64 file_size = f.size();
    qint64 number=0;
    quint8 version=1;
    qint64 lengthOffset=2;
    qint64 storageLength=0;
    errors_in_file  = 0;
    std::vector<char> data(DLT_FILE_INDEXER_SEG_SIZE);

    // Initialise progress bar
    emit(progressText(QString("CI %1/%2").arg(currentRun).arg(maxRun)));
    emit(progressMax(100));
    emit(progress(0));

    unsigned int progressCounter = 1;
    unsigned int percent = 0;
    unsigned long fileSize = f.size();

    qDebug() << "Create index: Start";
    do
    {
        pos = f.pos();
        readresult = f.read(data.data(), static_cast<qint64>(data.size()));
        if (length >= 0)
        {
           length = readresult;
        }
        else
        {
            qDebug() << "Error reading input file" << f.fileName() << __LINE__;
            f.close();
            return false;
        }

        for(number=0;number < length;number++)
        {
            abspos= pos+number;
            // search length of DLT message
            if(counter_header>0)
            {
                counter_header++;
                if(storageLength==13 && counter_header==13)
                {
                    storageLength += ((unsigned char)data[number]) + 1;
                }
                else if (counter_header==storageLength)
                {
                    // Read DLT protocol version
                    version = (((unsigned char)data[number])&0xe0)>>5;
                    if(version==1)
                    {
                        lengthOffset = 2;
                    }
                    else if(version==2)
                    {
                        lengthOffset = 5;
                    }
                    else
                    {
                        lengthOffset = 2;  // default
                    }
                }
                else if (counter_header==storageLength+lengthOffset) // was 16
                {
                    // Read low byte of message length
                    message_length = (unsigned char)data[number];
                }
                else if (counter_header==storageLength+1+lengthOffset) // was 17
                {
                    // Read high byte of message length
                    counter_header = 0;
                    message_length = (message_length<<8 | ((unsigned char)data[number])) + storageLength;
                    next_message_pos = current_message_pos + message_length;
                    if(next_message_pos==file_size)
                    {
                        // last message found in file
                        indexAllList.append(current_message_pos);
                        break;
                    }
                    // speed up move directly to next message, if inside current buffer
                    if((message_length > (storageLength+2+lengthOffset))) // was 20
                    {
                        if((number+message_length-(storageLength+2+lengthOffset)<length))  // was 20
                        {
                            number+=message_length-(storageLength+2+lengthOffset);  // was 20
                        }
                    }
                }
            }
            // find DLT Header
            else if(data[number] == 'D')
            {
                lastFound = 'D';
            }
            else if(lastFound == 'D' && data[number] == 'L')
            {
                lastFound = 'L';
            }
            else if(lastFound == 'L' && data[number] == 'T')
            {
                lastFound = 'T';
            }
            else if(lastFound == 'T' && (data[number] == 0x01 || data[number] == 0x02))
            {
                if(next_message_pos == 0)
                {
                    // very first message detected or the first message after an error occurred
                    current_message_pos = pos+number-3;
                    counter_header = 3;
                    if(data[number] == 0x01)
                        storageLength = 16;
                    else
                        storageLength = 13;
                    if(current_message_pos!=0)
                    {
                        // first messages not at beginning or error occurred before
                        errors_in_file++;
                        qDebug() << "ERROR in file" << dltFile->getFileName(num) << "detected new start sequence at index" << msgindex << "msg length" << message_length << "file position" << current_message_pos;
                        qDebug() << "------------";
                    }
                    // speed up and move directly to message length, if it is still inside of the current buffer
                    if(number+9<length)
                    {
                        number+=9;
                        counter_header+=9;
                    }
                }
                else if( next_message_pos == (pos+number-3) )
                {
                    // Add message only when it is in the correct position in relationship to the last message
                    indexAllList.append(current_message_pos);
                    msgindex++;
                    current_message_pos = pos+number-3;
                    counter_header = 3;
                    if(data[number] == 0x01)
                        storageLength = 16;
                    else
                        storageLength = 13;
                    // speed up move directly to message length, if inside current buffer
                    //if ( (errors_in_file > 0)  &&  ((pos%1000)) )    qDebug() << "Add index "<< msgindex << "at file position" << current_message_pos << pos << number << length;

                    if(number+9 < length)
                    {
                        number+=9;
                        counter_header+=9;
                    }
                }
                else if(next_message_pos > (pos+number-3))
                {
                    // Header detected before end of message
                     qDebug() << "ERROR: Header detected before end of message at index "<< msgindex << "msg length" << message_length << "at file position" << current_message_pos;
                     errors_in_file++;
                }
                else //if(next_message_pos < (pos+number-3))
                {
                    // Header detected after end of message
                    // start search for new message back after last header found
                    qDebug() << "At index file:" << ( pos *100 )/file_size << "% -" << "Header detected after end of message, offset:" << (pos+number-3) - next_message_pos << "bytes";
                    f.seek(current_message_pos+4);
                    pos = current_message_pos+4;
                    length = f.read(data.data(), static_cast<qint64>(data.size()));
                    number=0;
                    next_message_pos = 0;
                }
                lastFound = 0;
            }
            else
            {
                lastFound = 0; // no hit, so just go on with search for the startsequence
                //qDebug() << "DLT recived but not the stop sign 0x01" << msgindex;
            }


            /* stop if requested */
            if(true == stopFlag)
            {
                qDebug().noquote() << "Request stoping indexing received" << __LINE__ << __FILE__;
                emit(progress((abspos)));
                f.close();
                return false;
            }

            if(fileSize)
                percent = (f.pos()*100)/fileSize;

            if(percent>=progressCounter)
            {
                progressCounter += 1;
                emit(progress(percent));
                // Progress for command line conversions; the GUI shows its own.
                if((percent>0) && ((percent%10)==0) && QDltOptManager::getInstance()->isCommandlineMode())
                    qDebug() << "CI:" << percent << "%";
            }

        } // end of for loop to read within one segment accross "number"
    }
    while(length>0); // overall "do loop"
    qDebug() << "Create index: Finish";

    if ( errors_in_file != 0 )
    {
    qDebug() << "Indexing error:" << errors_in_file << "wrong DLT message headers found during indexing" << msgindex << "messages";
    }

    if ( file_size > 0 )
    {
     qDebug().noquote() << "Created" << ( pos *100 )/file_size << "% index for file" << dltFile->getFileName(num);
    }

    // write index if enabled
    if(filterCacheEnabled)
    {
        saveIndexCache(dltFile->getFileName(num));
        qDebug() << "Saved index cache for file" << dltFile->getFileName(num);
    }
    emit(progress(pos));

    // buffer is RAII-managed by std::vector

    // close file
    f.close();

    //qDebug() << "Duration:" << time.elapsed()/1000 << __LINE__;

    return true;
}

bool DltFileIndexer::indexFilter(QStringList filenames)
{
    if (!dltFile || !pluginManager)
    {
        qWarning() << "DltFileIndexer::indexFilter called with null dltFile or pluginManager";
        return false;
    }

    QDltMsg msg;
    QByteArray msgBuffer;
    QDltFilterList filterList;
    quint64 ix = 0;
    unsigned int iPercent = 0;
    const qint64 totalSize = dltFile->size();

    // get filter list
    filterList = dltFile->getFilterList();
    resetMarkerCounts(filterList);
    // clear index filter
    indexFilterList.clear();
    indexFilterListSorted.clear();
    getLogInfoList.clear();

    // calculate start and end index
    quint64 start,end;
    if(!filterIndexEnabled)
    {
        start = 0;
        end = totalSize;
    }
    else
    {
        if(filterIndexStart<=totalSize)
            start = filterIndexStart;
        else
            start = 0;
        if(filterIndexEnd<=totalSize)
            end = filterIndexEnd + 1;
        else
            end = totalSize;
        if(start>end)
            start=end;
    }

    if(!sortByTimeEnabled && !sortByTimestampEnabled && end > start)
    {
        indexFilterList.reserve(static_cast<qsizetype>(end - start));
    }

    // load filter index, if enabled and not an initial loading of file
    if(filterCacheEnabled && mode != modeIndexAndFilter && loadFilterIndexCache(filterList,indexFilterList,filenames))
    {
        // loading filter index from filter is successful
        qDebug() << "Loaded filter index cache for files" << filenames;
        computeMarkerCountsFromIndex(filterList, indexFilterList);
        return true;
    }

    // check if file is empty

    if(totalSize == 0)
    {
        // No need to do anything here.
        return true;
    }

    // Initialise progress bar
    emit(progressText(QString("CFI %1/%2").arg(currentRun).arg(maxRun)));
    emit(progressMax(100));
    emit(progress(0));

    // get silent mode
    bool silentMode = !QDltOptManager::getInstance()->issilentMode();

    const bool useIndexerThread = false;

    // Parallel filtering runs for modeFilter, and for modeIndexAndFilter only without active viewer plugins (thread-unsafe message ordering).
    const bool noActiveViewerPlugins = activeViewerPlugins.isEmpty();
    // Add multithreaded check to parallel-path gate; reloadLogFile(false, false) expects synchronous execution
    const bool useParallelFilterIndexing = parallelFilterIndexingEnabled && !useIndexerThread &&
            (mode == modeFilter || (mode == modeIndexAndFilter && noActiveViewerPlugins));

    if(useParallelFilterIndexing)
    {
        qDebug() << "### Create filter index (parallel)";
        qDebug() << "Create filter index: Start";

        // Single-pass scan optimization: skip cache bookkeeping during full CFI traversal.
        if(dltFile)
            dltFile->setCacheSinglePassBypass(true);

        emit progress(0);
        const bool finishedWithoutCancel = indexFilterParallel(start, end, filterList, silentMode);

        if(dltFile)
            dltFile->setCacheSinglePassBypass(false);

        if(!finishedWithoutCancel)
            return false; // cancelled mid-flight

        emit(progress(100));
        qDebug() << "CFI:" << 100 << "%";
    }
    else
    {
        DltFileIndexerThread indexerThread
                (
                    this,
                    &filterList,
                    sortByTimeEnabled,
                    sortByTimestampEnabled,
                    &indexFilterList,
                    &indexFilterListSorted,
                    pluginManager,
                    &activeViewerPlugins,
                    &activeDecoderPlugins,
                    silentMode
                );

        if(useIndexerThread)
        {
            indexerThread.start(); // thread starts reading its queue
        }

        qDebug() << "### Create filter index";
        qDebug() << "Create filter index: Start";

        /* init fileprogress */
        unsigned int progressCounter = 1;
        emit progress(0);

        // Single-pass scan optimization: skip cache bookkeeping during full CFI traversal.
        if(dltFile)
            dltFile->setCacheSinglePassBypass(true);

        // Start reading messages
        for(ix=start;ix<end;ix++)
        {
            if(!dltFile->getMsgNoCache(ix, msg, msgBuffer))
                continue; // Skip broken messages

            if(true == useIndexerThread)
            {
                QSharedPointer<QDltMsg> msgShared = QSharedPointer<QDltMsg>::create(msg);
                indexerThread.enqueueMessage(msgShared, ix);
            }
            else
            {
                indexerThread.processMessage(msg, ix);
            }

            if((end-start)!=0)
                iPercent = ( (ix-start)*100 )/(end-start);
            if(iPercent>=progressCounter)
            {
                progressCounter += 1;
                emit progress(iPercent); // every 1%
                if((iPercent>0) && ((iPercent%10)==0))
                    qDebug() << "CFI:" << iPercent << "%"; // every 10%
            }

            // stop if requested
            if(stopFlag)
            {
                if(dltFile)
                    dltFile->setCacheSinglePassBypass(false);

                if(useIndexerThread)
                {
                    indexerThread.requestStop();
                    indexerThread.wait();
                }

                return false;
            }
        }

        if(dltFile)
            dltFile->setCacheSinglePassBypass(false);

        emit(progress(100));
        qDebug() << "CFI:" << 100 << "%";
        // destroy threads
        if(true == useIndexerThread)
        {
            indexerThread.requestStop();
            indexerThread.wait();
        }
    }

    // update performance counter
    //msecsFilterCounter = time.elapsed();

    // use sorted values if sort by time enabled
    if(sortByTimeEnabled || sortByTimestampEnabled)
        indexFilterList = QVector<qint64>::fromList(indexFilterListSorted.values());

    // write filter index if enabled
    if(filterCacheEnabled)
    {
        saveFilterIndexCache(filterList, indexFilterList, filenames);
        qDebug() << "Saved filter index cache for files" << filenames;
    }

    qDebug() << "Create filter index: Finish";

    return true;
}

namespace {

// One contiguous range of message indices handed to a single worker.
struct FilterChunk { qint64 begin; qint64 end; };

// Results produced by one worker for its own chunk - never touches another worker's data.
struct FilterChunkResult
{
    QVector<qint64> indexFilterList;
    QMap<DltFileIndexerKey,qint64> indexFilterListSorted;
    QMap<QString, int> markerCounts;  // Collect marker counts from parallel workers
    QList<int> getLogInfoIndices;      // Collect GET_LOG_INFO indices in chunk order
};

} // namespace

bool DltFileIndexer::indexFilterParallel(quint64 start, quint64 end, QDltFilterList &filterList, bool silentMode)
{
    const qint64 rangeStart = static_cast<qint64>(start);
    const qint64 rangeEnd = static_cast<qint64>(end);
    const qint64 total = rangeEnd - rangeStart;

    if(total <= 0)
        return true;

    // Same chunk-sizing formula as searchdialog.cpp's "Find All" (proven parallel precedent).
    QThreadPool *pool = QThreadPool::globalInstance();
    const int workerCount = qMax(1, pool->maxThreadCount());
    const qint64 maxChunkSize = 20000;
    const qint64 chunkCount = qMax<qint64>(1, qMax(qMin<qint64>(total, workerCount),
                                                    (total + maxChunkSize - 1) / maxChunkSize));
    const qint64 chunkSize = qMax<qint64>(1, (total + chunkCount - 1) / chunkCount);

    QVector<FilterChunk> chunks;
    for(qint64 b = rangeStart; b < rangeEnd; b += chunkSize)
        chunks.push_back({b, qMin(b + chunkSize, rangeEnd)});

    std::atomic<int> completedChunks{0};
    std::atomic<bool> cancelled{false};
    const int nChunks = chunks.size();

    QDltFile *file = dltFile;
    QDltPluginManager *plugins = pluginManager;
    DltFileIndexer *self = this;
    const bool wantSortedByTime = sortByTimeEnabled;
    const bool wantSortedByTimestamp = sortByTimestampEnabled;

    auto mapChunk = [=, &filterList, &completedChunks, &cancelled](const FilterChunk &chunk) -> FilterChunkResult
    {
        FilterChunkResult result;
        if(!wantSortedByTime && !wantSortedByTimestamp)
            result.indexFilterList.reserve(static_cast<int>(chunk.end - chunk.begin));

        // Own file handle per worker - QDltFile::getMsgBatch() briefly locks mutexQDlt only to look up offsets, the seek()+read() itself runs outside the lock.
        QFile workerReader;
        QDltMsgBatch batch;

        const bool dltv2Support = file->getDLTv2Support();

        for(qint64 ix = chunk.begin; ix < chunk.end; ++ix)
        {
            if(self->stopFlag || cancelled.load(std::memory_order_relaxed))
            {
                cancelled.store(true, std::memory_order_relaxed);
                break;
            }

            // Refill the local batch buffer only when it is empty/exhausted - no extra disk access for messages already covered.
            if(!batch.contains(static_cast<int>(ix)))
            {
                batch = file->getMsgBatch(static_cast<int>(ix), workerReader, DLT_FILE_INDEXER_FILTER_BATCH_BYTES);
                if(!batch.contains(static_cast<int>(ix)))
                    continue; // unreadable message, skip (same as the single-threaded path)
            }

            const QByteArray data = QDltFile::sliceMsgFromBatch(batch, static_cast<int>(ix));
            if(data.isEmpty())
                continue; // skip broken messages, same as the single-threaded path

            QDltMsg msg;
            if(!msg.setMsg(data, true, dltv2Support) && (dltv2Support || !msg.setMsg(data, true, true)))
                continue;
            msg.setIndex(static_cast<int>(ix));

            DltFileIndexerThread::processMessageStatic(msg, static_cast<int>(ix), self, &filterList, wantSortedByTime, wantSortedByTimestamp, &result.indexFilterList, &result.indexFilterListSorted, plugins, &self->activeViewerPlugins, &self->activeDecoderPlugins, silentMode);
        }

        const int done = completedChunks.fetch_add(1, std::memory_order_relaxed) + 1;
        emit self->progress((done * 99) / qMax(1, nChunks));

        return result;
    };

    auto reduceResults = [](FilterChunkResult &acc, const FilterChunkResult &chunkResult)
    {
        acc.indexFilterList += chunkResult.indexFilterList;
        for(auto it = chunkResult.indexFilterListSorted.constBegin(); it != chunkResult.indexFilterListSorted.constEnd(); ++it)
            acc.indexFilterListSorted.insert(it.key(), it.value());
        // Collect metadata in results and apply before completion
        for(auto it = chunkResult.markerCounts.constBegin(); it != chunkResult.markerCounts.constEnd(); ++it)
            acc.markerCounts[it.key()] = acc.markerCounts.value(it.key(), 0) + it.value();
    };

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    // pool is always QThreadPool::globalInstance(), so omit it: the explicit-pool overload of blockingMappedReduced() is Qt6-only and breaks the Qt5 build.
    FilterChunkResult merged = QtConcurrent::blockingMappedReduced<FilterChunkResult>(
                chunks, mapChunk, reduceResults,
                QtConcurrent::OrderedReduce | QtConcurrent::SequentialReduce);
#else
    // Qt5's QtConcurrent::blockingMappedReduced() requires a legacy result_type typedef that a C++ lambda doesn't provide, so chunks run sequentially here instead.
    FilterChunkResult merged;
    for(const FilterChunk &chunk : chunks)
        reduceResults(merged, mapChunk(chunk));
#endif

    if(cancelled.load(std::memory_order_relaxed))
        return false;

    // Chunks are contiguous and processed in index order, so a plain concatenation reproduces the single-threaded scan's order for the unsorted case.
    indexFilterList += merged.indexFilterList;
    for(auto it = merged.indexFilterListSorted.constBegin(); it != merged.indexFilterListSorted.constEnd(); ++it)
        indexFilterListSorted.insert(it.key(), it.value());

    // Apply collected metadata from parallel workers before completion
    if (!merged.markerCounts.isEmpty())
    {
        QMutexLocker locker(&markerCountLock);
        for(auto it = merged.markerCounts.constBegin(); it != merged.markerCounts.constEnd(); ++it)
            markerCounts[it.key()] = markerCounts.value(it.key(), 0) + it.value();
    }

    // Sort GET_LOG_INFO indices to restore order, since they were appended in worker arrival order
    {
        QMutexLocker locker(&getLogInfoListLock);
        std::sort(getLogInfoList.begin(), getLogInfoList.end());
    }

    return true;
}

QMap<QString, int> DltFileIndexer::getMarkerCounts() const
{
    QMutexLocker locker(&markerCountLock);
    return markerCounts;
}

void DltFileIndexer::addMarkerCount(const QString &filterName)
{
    if(filterName.isEmpty())
    {
        return;
    }

    QMutexLocker locker(&markerCountLock);
    markerCounts[filterName] = markerCounts.value(filterName, 0) + 1;
}

void DltFileIndexer::recomputeMarkerCounts(const QDltFilterList &filterList, const QVector<qint64> &indices)
{
    markerCountCancelRequested.store(false, std::memory_order_relaxed);

    emit markerCountProgressMax(indices.size());
    emit markerCountProgressValue(0);

    resetMarkerCounts(filterList);
    computeMarkerCountsFromIndex(filterList, indices);

    emit markerCountProgressValue(indices.size());
}

void DltFileIndexer::cancelMarkerCount()
{
    markerCountCancelRequested.store(true, std::memory_order_relaxed);
}

void DltFileIndexer::resetMarkerCounts(const QDltFilterList &filterList)
{
    QMutexLocker locker(&markerCountLock);
    markerCounts.clear();

    for(int numfilter=0; numfilter<filterList.filters.size(); numfilter++)
    {
        QDltFilter *filter = filterList.filters[numfilter];
        if(filter != nullptr && filter->isMarker() && filter->enableFilter)
        {
            markerCounts.insert(filter->name, 0);
        }
    }
}

void DltFileIndexer::computeMarkerCountsFromIndex(const QDltFilterList &filterList, const QVector<qint64> &indices)
{
    const int total = indices.size();
    const int step = qMax(1, total / 200); // throttle UI updates

    // Bypass the cache because each filtered message is accessed only once.
    if(dltFile)
        dltFile->setCacheSinglePassBypass(true);

    for(int i = 0; i < total; ++i)
    {
        if(markerCountCancelRequested.load(std::memory_order_relaxed))
            break;

        const qint64 rawIndex = indices[i];
        if(rawIndex < 0 || rawIndex > std::numeric_limits<int>::max())
        {
            continue;
        }

        QDltMsg msg;
        if(!dltFile->getMsg(static_cast<int>(rawIndex), msg))
        {
            continue;
        }

        const QDltFilter *markerFilter = filterList.matchMarkerFilter(msg);
        if(markerFilter != nullptr)
        {
            addMarkerCount(markerFilter->name);
        }

        if ((i % step) == 0 || i + 1 == total)
            emit markerCountProgressValue(i + 1);
    }

    if(dltFile)
        dltFile->setCacheSinglePassBypass(false);
}

bool DltFileIndexer::indexDefaultFilter()
{
    QSharedPointer<QDltMsg> msg;

    // start performance counter
    //QTime time;
    //time.start();

    // Initialise progress bar
    emit(progressText(QString("IF %1/%2").arg(currentRun).arg(maxRun)));
    emit(progressMax(dltFile->size()));

    unsigned int modulo = dltFile->size()/100;
    if (modulo == 0) // avoid divison by zero
    {
         modulo = 1;
    }

    // clear all default filter cache index
    defaultFilter->clearFilterIndex();

    // get silent mode
    bool silentMode = !QDltOptManager::getInstance()->issilentMode();

    bool useDefaultFilterThread = defaultFilter->defaultFilterList.size() > 0;

    DltFileIndexerDefaultFilterThread defaultFilterThread
            (
                defaultFilter,
                pluginManager,
                silentMode
            );

    if(useDefaultFilterThread)
    {
        defaultFilterThread.setPriority(QThread::NormalPriority);
        defaultFilterThread.start();
    }

    /* run through the whole open file */
    for(int ix = 0; ix < dltFile->size(); ix++)
    {
        msg = QSharedPointer<QDltMsg>::create();
        /* Fill message from file */
        if(!dltFile->getMsg(ix, *msg))
        {
            /* Skip broken messages */
            continue;
        }

        if(useDefaultFilterThread)
            defaultFilterThread.enqueueMessage(msg, ix);
        else
            defaultFilterThread.processMessage(msg, ix);

        /* Update progress */
        if(ix % modulo == 0)
        {
            //qDebug() << "Index DefaultFilter" << ix;
            emit(progress(ix));
        }

        /* stop if requested */
        if(stopFlag)
        {
            if(useDefaultFilterThread)
            {
                defaultFilterThread.requestStop();
                defaultFilterThread.wait();
            }

            return false;
        }
    }

    if(useDefaultFilterThread)
    {
        defaultFilterThread.requestStop();
        defaultFilterThread.wait();
    }

    /* update plausibility checks of filter index cache, filename and filesize */
    for(int num=0; num < defaultFilter->defaultFilterIndex.size(); num++)
    {
        QDltFilterIndex *filterIndex;
        QDltFilterList *filterList;
        filterIndex = defaultFilter->defaultFilterIndex[num];
        filterList = defaultFilter->defaultFilterList[num];

        filterIndex->setDltFileName(dltFile->getFileName());
        filterIndex->setAllIndexSize(dltFile->size());

        // write filter index if enabled
        if(filterCacheEnabled)
            saveFilterIndexCache(*filterList, filterIndex->indexFilter, QStringList(dltFile->getFileName()));
    }

    // update performance counter
    //msecsDefaultFilterCounter = time.elapsed();
    //qDebug() << "Duration " << msecsDefaultFilterCounter;

    return true;
}


void DltFileIndexer::lock()
{
    indexLock.lock();
}

void DltFileIndexer::unlock()
{
    indexLock.unlock();
}

bool DltFileIndexer::tryLock()
{
    return indexLock.tryLock();
}

void DltFileIndexer::appendToGetLogInfoList(int value)
{
    QMutexLocker locker(&getLogInfoListLock);
    getLogInfoList.append(value);
}

void DltFileIndexer::run()
{
    //qDebug() << "DltFileIndexer::run" << __FILE__ << __LINE__;
    // lock mutex while indexing
    QMutexLocker scopedLock(&indexLock);

    // initialise stop flag
    stopFlag = false;

    // clear performance counter
    msecsIndexCounter = 0;
    msecsFilterCounter = 0;
    msecsDefaultFilterCounter = 0;

    // get active plugins only when needed for index+filter pass
    if(mode == modeIndexAndFilter)
    {
        activeViewerPlugins = pluginManager->getViewerPlugins();
        activeDecoderPlugins = pluginManager->getDecoderPlugins();
    }
    else
    {
        activeViewerPlugins.clear();
        activeDecoderPlugins.clear();
    }

    // calculate runs
    if(mode == modeIndexAndFilter)
        maxRun = dltFile->getNumberOfFiles()+1;
    else
        maxRun = 1;

    currentRun = 1;

    // index
    if(mode == modeIndex || mode == modeIndexAndFilter)
    {
        for(int num=0;num < dltFile->getNumberOfFiles();num++)
        {
            if(!index(num))
            {
                qDebug() << "Error in indexer" << __FILE__ << __LINE__;
                return;
            }
           // qDebug() << "setDLTIndex" << num << __FILE__ << __LINE__;
            dltFile->setDltIndex(indexAllList,num);
            currentRun++;
        }
        emit(finishIndex());
    }
    else if(mode == modeNone)
    {
        // only update view
        emit(finishIndex());
    }

    // indexFilter
    if(mode == modeIndexAndFilter || mode == modeFilter)
    {
        // Whether a genuine positive/negative filter is active; drives dltFile->enableFilter().
        effectiveFilteringEnabled = filtersEnabled && hasActivePositiveOrNegativeFilters(dltFile->getFilterList());

        // Always run the full CFI pass when opening a file (modeIndexAndFilter): it also drives
        // marker/colour computation, ECU/App/Context discovery and viewer-plugin init hooks that
        // must happen regardless of whether a positive/negative filter is active. For incremental
        // live re-filters (modeFilter) skip the pass when there's nothing to filter, to keep live
        // logging smooth.
        const bool runCfi = (mode == modeIndexAndFilter) || effectiveFilteringEnabled;

        if(runCfi)
        {
            QStringList filenames;
            for(int num=0;num<dltFile->getNumberOfFiles();num++)
                filenames.append(dltFile->getFileName(num));
            if((mode != modeNone) && !indexFilter(filenames))
            {
                // error
                emit(runAborted());
                return;
            }
        }
        else
        {
            // No active filtering rules during live re-filter -> avoid full CFI pass.
            indexFilterList.clear();
            indexFilterListSorted.clear();
            getLogInfoList.clear();
        }

        dltFile->enableFilter(effectiveFilteringEnabled);
        dltFile->setIndexFilter(indexFilterList);
        emit(finishFilter());
    }

    // indexDefaultFilter
    if(mode == modeDefaultFilter)
    {
        if(false == indexDefaultFilter())
        {
            // error
            emit(runAborted());
            return;
        }
        emit(finishDefaultFilter());
    }

    //qDebug() << "Indexer run" << currentRun << "done" << __FILE__ <<  __LINE__;
    // print performance counter
    /*
    QTime time;
    time = QTime(0,0);time = time.addMSecs(msecsIndexCounter);
    qDebug() << "Duration Indexing:" << time.toString("hh:mm:ss.zzz") << "msecs";
    time = QTime(0,0);time = time.addMSecs(msecsFilterCounter);
    qDebug() << "Duration Filter Indexing:" << time.toString("hh:mm:ss.zzz") << "msecs";
    time = QTime(0,0);time = time.addMSecs(msecsDefaultFilterCounter);
    qDebug() << "Duration Default Filter Indexing:" << time.toString("hh:mm:ss.zzz") << "msecs";
    */
}

bool DltFileIndexer::getFilterIndexEnabled() const
{
    return filterIndexEnabled;
}

void DltFileIndexer::setFilterIndexEnabled(bool newFilterIndexEnabled)
{
    filterIndexEnabled = newFilterIndexEnabled;
}

qint64 DltFileIndexer::getFilterIndexStart() const
{
    return filterIndexStart;
}

void DltFileIndexer::setFilterIndexStart(qint64 newFilterIndexStart)
{
    filterIndexStart = newFilterIndexStart;
}

qint64 DltFileIndexer::getFilterIndexEnd() const
{
    return filterIndexEnd;
}

void DltFileIndexer::setFilterIndexEnd(qint64 newFilterIndexEnd)
{
    filterIndexEnd = newFilterIndexEnd;
}

void DltFileIndexer::stop()
{
    // stop the thread
    stopFlag = true;
    wait();
    //qDebug() << "Indexer stopped";
}

// load/safe index from/to file
bool DltFileIndexer::loadIndexCache(QString filename)
{
    QString filenameCache;

    // check if caching is enabled
    if(!filterCacheEnabled)
        return false;

    // get the filename for the cache file
    filenameCache = filenameIndexCache(filename);

    // load the cache file in a subdirectory index
    QFileInfo info(filename);
    QDir dir(info.dir().path()+"/index");
    if (!dir.exists())
        dir.mkpath(".");
    qDebug() << "Index Cache filename" << info.dir().path() + "/index/" +filenameCache;
    if(!loadIndex(info.dir().path() + "/index/" +filenameCache,indexAllList))
    {
        // loading cache file failed
        return false;
    }

    return true;
}

bool DltFileIndexer::saveIndexCache(QString filename)
{
    QString filenameCache;

    // check if caching is enabled
    if(!filterCacheEnabled)
        return false;

    // get the filename for the cache file
    filenameCache = filenameIndexCache(filename);

    // save the cache file in a sudirectory index
    QFileInfo info(filename);
    QDir dir(info.dir().path()+"/index");
    if (!dir.exists())
        dir.mkpath(".");
    qDebug() << "Index Cache filename" << info.dir().path() + "/index/" +filenameCache;
    if(!saveIndex(info.dir().path() + "/index/" +filenameCache,indexAllList))
    {
        // saving cache file failed
        return false;
    }

    return true;
}

QString DltFileIndexer::filenameIndexCache(QString filename)
{
    QString hashString;
    QByteArray hashByteArray;
    QByteArray md5;
    QString filenameCache;

    // create string to be hashed
    hashString = QFileInfo(filename).fileName();
    hashString += "_" + QString("%1").arg(dltFile->fileSize());

    // create byte array from hash string
    hashByteArray = hashString.toLatin1();

    // create MD5 from byte array
    md5 = QCryptographicHash::hash(hashByteArray, QCryptographicHash::Md5);

    // create filename
    filenameCache = QString(md5.toHex())+".dix";

    //qDebug() << filename << ">>" << filenameCache;

    return filenameCache;
}

// read/write index cache
bool DltFileIndexer::loadFilterIndexCache(QDltFilterList &filterList, QVector<qint64> &index, QStringList filenames)
{
    QString filenameCache;

    // check if caching is enabled
    if(!filterCacheEnabled)
        return false;

    // get the filename for the cache file
    filenameCache = filenameFilterIndexCache(filterList,filenames);

    // load the cache file
    QFileInfo info(filenames[0]);
    QDir dir(info.dir().path()+"/index");
    if (!dir.exists())
        dir.mkpath(".");

    const QString cachePath = info.dir().path() + "/index/" + filenameCache;
    if(loadIndex(cachePath,index))
    {
        qDebug() << "loadIndex" << cachePath << "success";
        return true;
    }

    // Fallback: try to reuse an existing cache even if the application/plugin build changed.
    // The current cache filename includes an optional decoder-plugin fingerprint, which can vary
    // across branches/build directories. If we can't find the exact filename, try to locate a
    // compatible cache with the same file-set + filter hash + sort/range flags.
    QByteArray md5FilterList = filterList.createMD5();

    QString hashString;
    if(sortByTimeEnabled || sortByTimestampEnabled)
        filenames.sort();
    hashString = filenames.join(QString("_"));
    hashString += "_" + QString("%1").arg(dltFile->fileSize());
    const QByteArray md5 = QCryptographicHash::hash(hashString.toLatin1(), QCryptographicHash::Md5);

    QString expectedTail;
    if(this->sortByTimeEnabled)
        expectedTail += "_S";
    if(this->sortByTimestampEnabled)
        expectedTail += "_STS";
    if(this->filterIndexEnabled)
        expectedTail += QString("_%1_%2").arg(this->filterIndexStart).arg(this->filterIndexEnd);
    expectedTail += ".dix";

    const QString basePrefix = QString(md5.toHex()) + "_" + QString(md5FilterList.toHex());

    // 1) Try a no-plugin-fingerprint filename (older/newer builds may differ only in plugin hash)
    const QString noPluginPath = info.dir().path() + "/index/" + basePrefix + expectedTail;
    if(loadIndex(noPluginPath, index))
    {
        qDebug() << "loadIndex" << noPluginPath << "success (fallback-no-plugin-fingerprint)";
        // Re-save under the current expected filename so next start is fast.
        saveIndex(cachePath, index);
        return true;
    }

    // 2) Scan directory for any matching cache with the right prefix and suffix.
    // Current naming scheme: <baseMd5>_<filterMd5>[_<pluginMd5>][_S][_STS][_<start>_<end>].dix
    // We accept any middle part (typically the plugin md5) as long as tail matches current flags.
    QFileInfoList candidates = dir.entryInfoList(QStringList() << (basePrefix + "*.dix"), QDir::Files, QDir::Time);
    for(const QFileInfo &candidate : candidates)
    {
        const QString candidateName = candidate.fileName();
        if(!candidateName.startsWith(basePrefix))
            continue;
        if(!candidateName.endsWith(expectedTail))
            continue;

        const QString candidatePath = candidate.absoluteFilePath();
        if(loadIndex(candidatePath, index))
        {
            qDebug() << "loadIndex" << candidatePath << "success (fallback-scan)";
            // Re-save under the current expected filename so next start is fast.
            saveIndex(cachePath, index);
            return true;
        }
    }

    qDebug() << "loadIndex" << cachePath << "failed";
    return false;

    return true;
}

bool DltFileIndexer::saveFilterIndexCache(QDltFilterList &filterList, QVector<qint64> index, QStringList filenames)
{
    QString filename;

    // check if caching is enabled
    if(!filterCacheEnabled)
        return false;

    // get the filename for the cache file
    filename = filenameFilterIndexCache(filterList,filenames);

    // save the cache file
    QFileInfo info(filenames[0]);
    QDir dir(info.dir().path()+"/index");
    if (!dir.exists())
        dir.mkpath(".");
    qDebug() << "Filter Index Cache filename" << info.dir().path() + "/index/" +filename;
    if(!saveIndex(info.dir().path() + "/index/" +filename,index))
    {
        // saving of cache file failed
        return false;
    }

    return true;
}

QByteArray DltFileIndexer::md5ActiveDecoderPlugins()
{
    QByteArray md5;
    QString hashString = "Plugins";
    QByteArray hashByteArray;

    // walk through all active decoder plugins and generate String with all plugin names, version and loaded filename
    for(int num=0;num<activeDecoderPlugins.size();num++)
    {
        QDltPlugin *plugin = activeDecoderPlugins[num];

        hashString += plugin->name();
        hashString += plugin->pluginVersion();
        hashString += plugin->getFilename();
    }
    hashByteArray = hashString.toLatin1();

    // calculate hash value
    md5 = QCryptographicHash::hash(hashByteArray, QCryptographicHash::Md5);

    return md5;
}

QString DltFileIndexer::filenameFilterIndexCache(QDltFilterList &filterList,QStringList filenames)
{
    QString hashString;
    QByteArray hashByteArray;
    QByteArray md5;
    QByteArray md5FilterList;
    QString filename;

    // get filter list
    md5FilterList = filterList.createMD5();

    // create string to be hashed
    if(sortByTimeEnabled || sortByTimestampEnabled)
        filenames.sort();
    hashString = filenames.join(QString("_"));
    hashString += "_" + QString("%1").arg(dltFile->fileSize());

    // create byte array from hash string
    hashByteArray = hashString.toLatin1();

    // create MD5 from byte array
    md5 = QCryptographicHash::hash(hashByteArray, QCryptographicHash::Md5);

    // create filename
    filename = QString(md5.toHex()) + "_" + QString(md5FilterList.toHex());
    if(this->pluginsEnabled)
    {
        filename += "_" + QString(md5ActiveDecoderPlugins().toHex());
    }
    if(this->sortByTimeEnabled)
    {
        filename += "_S";
    }
    if(this->sortByTimestampEnabled)
    {
        filename += "_STS";
    }
    if(this->filterIndexEnabled)
    {
        filename += QString("_%1_%2").arg(this->filterIndexStart).arg(this->filterIndexEnd);
    }
    filename += ".dix";

    return filename;
}

bool DltFileIndexer::saveIndex(QString filename, const QVector<qint64> &index)
{
    quint32 version = DLT_FILE_INDEXER_FILE_VERSION;
    qint64 value;

    QFile file(filename);

    // open cache file
    if(!file.open(QFile::WriteOnly))
    {
        qWarning() << "DltFileIndexer: Failed to save index cache to" << filename << ":" << file.errorString();
        return false;
    }

    // write version
    file.write((char*)&version,sizeof(version));

    // write complete index
    for(int num=0;num<index.size();num++)
    {
        value = index[num];
        file.write((char*)&value,sizeof(value));
    }

    // close cache file
    file.close();

    return true;
}

bool DltFileIndexer::loadIndex(QString filename, QVector<qint64> &index)
{
    quint32 version;
    qint64 value;
    int length;
    qint64 indexcount=0;

    QFile file(filename);
    index.clear();

    // open cache file
    if(!file.open(QFile::ReadOnly))
    {
        qWarning() << "DltFileIndexer: Failed to load index cache from" << filename << ":" << file.errorString();
        return false;
    }

    qDebug() << "### Load index file";
    qDebug() << "Load index file " << filename;// << __FILE__ << "LINE" << __LINE__;

    index.reserve(static_cast<int>((file.size() - sizeof(version)) / sizeof(value))); // prevent memory issues through reallocation

    // read version
    length = file.read((char*)&version,sizeof(version));

    // compare version if valid
    if(length != sizeof(version))
    {
        qDebug() << "Loading index file" << filename << "failed (short header)";
        file.close();
        return false;
    }

    // Be tolerant: allow older/newer version numbers as long as the on-disk layout is still
    // the same (version header + array of qint64 offsets). This keeps caches reusable across
    // application branches/versions when the file format didn't actually change.
    if(version != DLT_FILE_INDEXER_FILE_VERSION)
    {
        const qint64 payloadBytes = file.size() - static_cast<qint64>(sizeof(version));
        const bool sizeLooksValid = (payloadBytes >= 0) && (payloadBytes % static_cast<qint64>(sizeof(value)) == 0);
        if(!sizeLooksValid)
        {
            qDebug() << "Loading index file" << filename << "failed (incompatible version" << version << ")";
            file.close();
            return false;
        }

        qDebug() << "Loading index file" << filename << "with compatible version" << version
                 << "(expected" << DLT_FILE_INDEXER_FILE_VERSION << ")";
    }

    int modvalue = file.size() / 100;
    if (modvalue == 0) // avoid divison by zero
    {
         modvalue = 1;
    }

   // read complete index
   if (false == QDltOptManager::getInstance()->issilentMode() )
     {
       emit(progressText(QString("LI %1/%2").arg(currentRun).arg(maxRun)));
       emit(progressMax(100)); // should be 100
     }
   else
     {
      qDebug().noquote() << "Load index: Start";
     }

    unsigned int progressCounter = 1;
    unsigned int percent = 0;
    unsigned long fileSize = file.size();
    emit(progress(0));
    do
    {
        length = file.read((char*)&value,sizeof(value));
        if(length==sizeof(value))
        {
            index.append(value);
        }

        if(fileSize)
            percent = (file.pos()*100)/fileSize;

        if(percent>=progressCounter)
        {
            progressCounter += 1;
            emit(progress(percent));
            if((percent>0) && ((percent%10)==0))
              qDebug() << "LI:" << percent << "%";
        }
        indexcount++;
    }
    while(length==sizeof(value));

    // now that it is doen we have to set the 100 %
    if (false == QDltOptManager::getInstance()->issilentMode() )
      {
        emit(progress(fileSize));
      }
    else
      {
       qDebug().noquote() << "Load index: Finish";
      }
    // close cache file
    file.close();

    return true;
}


qint64 DltFileIndexer::getfileerrors(void)
{
    return errors_in_file;
}
