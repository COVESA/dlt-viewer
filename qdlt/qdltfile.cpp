/**
 * @licence app begin@
 * Copyright (C) 2011-2012  BMW AG
 *
 * This file is part of COVESA Project Dlt Viewer.
 *
 * Contributions are licensed to the COVESA Alliance under one or more
 * Contribution License Agreements.
 *
 * \copyright
 * This Source Code Form is subject to the terms of the
 * Mozilla Public License, v. 2.0. If a  copy of the MPL was not distributed with
 * this file, You can obtain one at http://mozilla.org/MPL/2.0/.
 *
 * \author Alexander Wenzel <alexander.aw.wenzel@bmw.de> 2011-2012
 *
 * \file qdlt.cpp
 * For further information see http://www.covesa.global/.
 * @licence end@
 */

#include <QFile>
#include <QtDebug>

#include <algorithm>

#include <QHash>

#include "qdltfile.h"

extern "C"
{
#include "dlt_common.h"
}

QDltFile::QDltFile()
{
    filterFlag = false;
    sortByTimeFlag = false;
    sortByTimestampFlag = false;
    /* Parse DLTv2 messages by default. QDltMsg::setMsg() uses the DLTv1 branch
     * for DLTv1 messages anyway, while without DLTv2 support a DLTv2 message
     * is parsed as DLTv1 garbage without an error, so the retry of
     * QDltFile::getMsgNoCache() never runs. The GUI sets this from the
     * settings. */
    dltv2Support = true;

    recentRequestedIndices.fill(-1);
    cache.setMaxCost(1000);
    cacheEnable = true;
}

QDltFile::~QDltFile()
{
    clear();
}

bool QDltFile::shouldUseMessageCache(int index) const
{
    if(lastRequestedMsgIndex < 0)
    {
        lastRequestedMsgIndex = index;
        sequentialAccessStreak = 0;
        sequentialScanMode = false;
        return true;
    }

    const int step = index - lastRequestedMsgIndex;
    lastRequestedMsgIndex = index;

    // Bulk scans typically read strictly adjacent rows. Disable cache churn after a short warm-up.
    if(step == 1 || step == -1)
    {
        if(sequentialAccessStreak < 1024)
        {
            ++sequentialAccessStreak;
        }
        if(sequentialAccessStreak >= 32)
        {
            sequentialScanMode = true;
        }
        return !sequentialScanMode;
    }

    // Any non-adjacent jump indicates random/semi-random access, where cache helps again.
    sequentialAccessStreak = 0;
    sequentialScanMode = false;
    return true;
}

bool QDltFile::shouldAdmitCacheInsertLocked(int index) const
{
    for(const int recentIndex : recentRequestedIndices)
    {
        if(recentIndex == index)
        {
            recentRequestedIndices[recentRequestedWritePos] = index;
            recentRequestedWritePos = (recentRequestedWritePos + 1) % kRecentAccessWindow;
            return true;
        }
    }

    recentRequestedIndices[recentRequestedWritePos] = index;
    recentRequestedWritePos = (recentRequestedWritePos + 1) % kRecentAccessWindow;
    return false;
}

void QDltFile::setCacheSize(qsizetype cost)
{
    if(cost==0)
    {
        cacheEnable = false;
        cache.setMaxCost(1);
    }
    else
    {
        cacheEnable = true;
        cache.setMaxCost(cost);
    }
}

void QDltFile::resetCacheAccessPattern()
{
    lastRequestedMsgIndex = -1;
    sequentialAccessStreak = 0;
    sequentialScanMode = false;
}

void QDltFile::setCacheSinglePassBypass(bool enabled)
{
    // Atomic store: no lock needed, getMsg() reads this flag without holding mutexQDlt.
    cacheSinglePassBypass.store(enabled, std::memory_order_relaxed);
}

void QDltFile::setDLTv2Support(bool _dltv2Support)
{
    dltv2Support = _dltv2Support;
}

bool QDltFile::getDLTv2Support() const
{
    return dltv2Support;
}

void QDltFile::clear()
{
    QMutexLocker locker(&mutexQDlt);
    for(int num=0;num<files.size();num++)
    {
        if(files[num]->infile.isOpen()) {
             files[num]->infile.close();
        }
        delete(files[num]);
    }
    files.clear();

    cache.clear();
    lastRequestedMsgIndex = -1;
    sequentialAccessStreak = 0;
    sequentialScanMode = false;
    recentRequestedIndices.fill(-1);
    recentRequestedWritePos = 0;

    indexFilter.clear();
    indexFilterBase.clear();

    manualMarkerIndices.clear();
    bumpSearchSnapshotGenerationLocked();
}

int QDltFile::getNumberOfFiles() const
{
    return files.size();
}

void QDltFile::setDltIndex(QVector<qint64> &_indexAll, int num)
{
    QMutexLocker locker(&mutexQDlt);
    if(num<0 || num>=files.size())
    {
        return;
    }

    files[num]->indexAll = _indexAll;
    bumpSearchSnapshotGenerationLocked();
}

int QDltFile::sizeLocked() const
{
    int size=0;
    for(int num=0;num<files.size();num++)
    {
      if (nullptr!=files[num])
         size += files[num]->indexAll.size();
    }

    return size;
}

int QDltFile::size() const
{
    QMutexLocker locker(&mutexQDlt);
    return sizeLocked();
}

qint64 QDltFile::fileSize() const
{
    QMutexLocker locker(&mutexQDlt);
    qint64 size=0;

    for(int num=0;num<files.size();num++)
    {
      if (nullptr!=files[num])
         size += files[num]->infile.size();
    }

    return size;
}

int QDltFile::sizeFilter() const
{
    QMutexLocker locker(&mutexQDlt);
    if(filterFlag)
        return indexFilter.size();

    return sizeLocked();
}

int QDltFile::calculateHeaderSize(quint8 htyp)
{
    // Base DLT standard header size (HTYP (1) + MCNT (1) + LEN (2))
    int size = 4; 
    
    // Add standard header extra fields using DLT constants
    if (DLT_IS_HTYP_WEID(htyp)) size += DLT_SIZE_WEID; // ECU ID
    if (DLT_IS_HTYP_WSID(htyp)) size += DLT_SIZE_WSID; // Session ID  
    if (DLT_IS_HTYP_WTMS(htyp)) size += DLT_SIZE_WTMS; // Timestamp
    
    // Add extended header if UEH flag is set
    if (DLT_IS_HTYP_UEH(htyp)) {
        size += 10; // Extended header: MSIN (1) + NOAR (1) + APID (4) + CTID (4)
    }
    return size;
}

quint32 QDltFile::alignedStorageSize(quint32 size)
{
    constexpr int STORAGE_ALIGNMENT = 4;
    return ((size + STORAGE_ALIGNMENT - 1) / STORAGE_ALIGNMENT) * STORAGE_ALIGNMENT;
}

void QDltFile::setManualMarkerIndices(const QList<unsigned long int> &indices)
{
    QSet<qint64> newSet;
    newSet.reserve(indices.size());
    for(const auto &idx : indices)
    {
        newSet.insert(static_cast<qint64>(idx));
    }

    QMutexLocker locker(&mutexQDlt);
    if(newSet == manualMarkerIndices)
        return;

    manualMarkerIndices = std::move(newSet);
    recomputeEffectiveIndexFilterLocked();
}

bool QDltFile::open(QString _filename, bool append)
{
    qDebug() << "Open file" << _filename << "started";

    /* check if file is already opened */
    if(!append) {
        clear();
        // Reset size counters when opening new file
        totalStorageSize = 0;
        totalPayloadSize = 0;
        totalMessageSize = 0;
    }

    /* create new file item */
    QDltFileItem *item = new QDltFileItem();

    /* set new filename */
    item->infile.setFileName(_filename);

    /* open the log file read only */
    const bool opened = item->infile.open(QIODevice::ReadOnly);

    {
        QMutexLocker locker(&mutexQDlt);
        files.append(item);
        bumpSearchSnapshotGenerationLocked();
    }

    if(!opened)
    {
        /* open file failed */
        qWarning() << "open of file" << _filename << "failed";
        return false;
    }

    return true;
}

quint64 QDltFile::getTotalStorageSize() { 
    if (totalStorageSize == 0 && size() > 0) {
        calculateTotalSizes();
    }
    return totalStorageSize; 
}

quint64 QDltFile::getTotalPayloadSize() { 
    if (totalPayloadSize == 0 && size() > 0) {
        calculateTotalSizes();
    }
    return totalPayloadSize; 
}

quint64 QDltFile::getTotalMessageSize() { 
    if (totalMessageSize == 0 && size() > 0) {
        calculateTotalSizes();
    }
    return totalMessageSize; 
}

void QDltFile::clearIndex()
{
    QMutexLocker locker(&mutexQDlt);
    for(int num=0;num<files.size();num++)
    {
        files[num]->indexAll.clear();
    }
    
    // Reset size counters when clearing index
    totalStorageSize = 0;
    totalPayloadSize = 0;
    totalMessageSize = 0;
    bumpSearchSnapshotGenerationLocked();
}

bool QDltFile::createIndex()
{
    bool ret = false;


    clearIndex();

    /* Example to use QtConcurrent to call updateIndex in separate Thread*/
    //QFuture<bool> f = QtConcurrent::run(this, &QDltFile::updateIndex);
    //f.waitForFinished();

    ret = updateIndex();

    //qDebug() << "Create index finished - " << size() << "messages found";

    return ret;
}

bool QDltFile::updateIndex()
{
    QByteArray buf;
    qint64 pos = 0;
    quint16 last_message_length = 0;
    quint8 version=1;
    qint64 lengthOffset=2;
    qint64 storageLength=0;

    mutexQDlt.lock();

    for(int numFile=0;numFile<files.size();numFile++)
    {
        /* check if file is already opened */
        if(false == files[numFile]->infile.isOpen())
        {
            qDebug() << "updateMsg: Infile is not open" << files[numFile]->infile.fileName() << __FILE__ << "line" << __LINE__;
            mutexQDlt.unlock();
            return false;
        }


        /* start at last found position */
        if(files[numFile]->indexAll.size())
        {
            /* move behind last found position */
            const QVector<qint64>* const_indexAll = &(files[numFile]->indexAll);
            pos = (*const_indexAll)[files[numFile]->indexAll.size()-1];

            // first move to beginnng of last found message
            files[numFile]->infile.seek(pos);

            // read and get file storage length
            buf = files[numFile]->infile.read(14);
            if(((unsigned char)buf.at(3))==2)
            {
                storageLength = 14 + ((unsigned char)buf.at(13));
            }
            else
            {
                storageLength = 16;
            }

            // read and  get last message length
            files[numFile]->infile.seek(pos + storageLength);
            buf = files[numFile]->infile.read(7);
            version = (((unsigned char)buf.at(0))&0xe0)>>5;
            if(version==2)
            {
                lengthOffset = 5;
            }
            else
            {
                lengthOffset = 2;  // default
            }
            last_message_length = (unsigned char)buf.at(lengthOffset); // was 0
            last_message_length = (last_message_length<<8 | ((unsigned char)buf.at(lengthOffset+1))) + storageLength; // was 1

            // move just behind the next expected message
            pos += (last_message_length - 1);
            files[numFile]->infile.seek(pos);
        }
        else {
            /* the file was empty the last call */
            files[numFile]->infile.seek(0);
        }

        /* Align kbytes, 1MB read at a time */
        static const int READ_BUF_SZ = 1024 * 1024;

        /* walk through the whole file and find all DLT0x01 markers */
        /* store the found positions in the indexAll */
        char lastFound = 0;
        qint64 current_message_pos = 0;
        qint64 next_message_pos = 0;
        int counter_header = 0;
        quint16 message_length = 0;
        quint16 dltMessageLengthOnly = 0; // message_length before the storage-header offset is added
        quint8 current_htyp = 0;
        qint64 file_size = files[numFile]->infile.size();
        qint64 errors_in_file  = 0;

        quint8 progressNextCmdOutput=10;
        while(true)
        {
            // Progress for command line conversions; callers can turn it off with setProgressOutputEnabled().
            if( (file_size>0) && ((pos*100/file_size)>=progressNextCmdOutput))
            {
                if(progressOutputEnabled)
                    qDebug() << "CI:" << pos*100/file_size << "%";
                progressNextCmdOutput+=10;
            }

            /* read buffer from file */
            buf = files[numFile]->infile.read(READ_BUF_SZ);
            if(buf.isEmpty())
                break; // EOF

            /* Use primitive buffer for faster access */
            int cbuf_sz = buf.size();
            const char *cbuf = buf.constData();

            /* find marker in buffer */
            for(int num=0;num<cbuf_sz;num++) {
                // search length of DLT message
                if(counter_header>0)
                {
                    counter_header++;
                    if(storageLength==13 && counter_header==13)
                    {
                        storageLength += ((unsigned char)cbuf[num]) + 1;
                    }
                    else if (counter_header==storageLength)
                    {
                        // Read DLT protocol version
                        current_htyp = (unsigned char)cbuf[num];
                        version = (((unsigned char)cbuf[num])&0xe0)>>5;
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
                    else if (counter_header==(storageLength+lengthOffset)) // was 16
                    {
                        // Read low byte of message length
                        message_length = (unsigned char)cbuf[num];
                    }
                    else if (counter_header==(storageLength+1+lengthOffset)) // was 17
                    {
                        // Read high byte of message length
                        counter_header = 0;
                        message_length = (message_length<<8 | ((unsigned char)cbuf[num]));
                        dltMessageLengthOnly = message_length;
                        message_length += storageLength;
                        next_message_pos = current_message_pos + message_length;
                        if(next_message_pos==file_size)
                        {
                            // last message found in file
                            files[numFile]->indexAll.append(current_message_pos);
                            accumulateMessageSizeLocked(message_length, dltMessageLengthOnly, current_htyp);
                            break;
                        }
                        // speed up move directly to next message, if inside current buffer
                        if((message_length > storageLength+2+lengthOffset)) // was 20
                        {
                            if((num+message_length-(storageLength+2+lengthOffset)<cbuf_sz))  // was 20
                            {
                                num+=message_length-(storageLength+2+lengthOffset);  // was 20
                            }
                        }
                    }
                }
                else if(cbuf[num] == 'D')
                {
                    lastFound = 'D';
                }
                else if(lastFound == 'D' && cbuf[num] == 'L')
                {
                    lastFound = 'L';
                }
                else if(lastFound == 'L' && cbuf[num] == 'T')
                {
                    lastFound = 'T';
                }
                else if(lastFound == 'T' && (cbuf[num] == 0x01 || cbuf[num] == 0x02))
                {
                    if(next_message_pos == 0)
                    {
                        // first message detected or first message after error
                        current_message_pos = pos+num-3;
                        counter_header = 3;
                        if(cbuf[num] == 0x01)
                            storageLength = 16;
                        else
                            storageLength = 13;
                        if(current_message_pos!=0)
                        {
                            // first messages not at beginning or error occurred before
                            errors_in_file++;
                        }
                        // speed up move directly to message length, if inside current buffer
                        if(num+9<cbuf_sz)
                        {
                            num+=9;
                            counter_header+=9;
                        }
                    }
                    else if( next_message_pos == (pos+num-3) )
                    {
                        // Add message only when it is in the correct position in relationship to the last message
                        files[numFile]->indexAll.append(current_message_pos);
                        accumulateMessageSizeLocked(message_length, dltMessageLengthOnly, current_htyp);
                        current_message_pos = pos+num-3;
                        counter_header = 3;
                        if(cbuf[num] == 0x01)
                            storageLength = 16;
                        else
                            storageLength = 13;
                        // speed up move directly to message length, if inside current buffer
                        if(num+9<cbuf_sz)
                        {
                            num+=9;
                            counter_header+=9;
                        }
                    }
                    else if(next_message_pos > (pos+num-3))
                    {
                        // Header detected before end of message
                    }
                    else
                    {
                        // Header detected after end of message
                        // start search for new message back after last header found
                        files[numFile]->infile.seek(current_message_pos+4);
                        pos = current_message_pos+4;
                        buf = files[numFile]->infile.read(READ_BUF_SZ);
                        cbuf_sz = buf.size();
                        cbuf = buf.constData();
                        num=0;
                        next_message_pos = 0;
                    }
                    lastFound = 0;
                }
                else
                {
                    lastFound = 0;
                }
            }
            pos += cbuf_sz;
        }
    }

    mutexQDlt.unlock();

    /* success */
    return true;
}


bool QDltFile::createIndexFilter()
{
    {
        QMutexLocker locker(&mutexQDlt);
        indexFilterBase.clear();
        recomputeEffectiveIndexFilterLocked();
    }

    return updateIndexFilter();
}

bool QDltFile::updateIndexFilter()
{
    QDltMsg msg;
    QByteArray buf;
    QVector<qint64> newIndexFilterBase;
    int index = 0;

    {
        QMutexLocker locker(&mutexQDlt);
        newIndexFilterBase = indexFilterBase;
        if(!newIndexFilterBase.isEmpty())
            index = static_cast<int>(newIndexFilterBase.last()) + 1;
    }

    quint8 progressNextCmdOutput=10;
    for(int num=index;num<size();num++) {

        if( (size()>0) && ((num*100/size())>=progressNextCmdOutput))
        {
            qDebug() << "CFI:" << num*100/size() << "%";
            progressNextCmdOutput+=10;
        }

        buf = getMsg(num);
        if(!buf.isEmpty()) {
            msg.setMsg(buf,true,dltv2Support);
            msg.setIndex(num);
            if(checkFilter(msg)) {
                newIndexFilterBase.append(num);
            }
        }

    }

    {
        QMutexLocker locker(&mutexQDlt);
        indexFilterBase = std::move(newIndexFilterBase);
        recomputeEffectiveIndexFilterLocked();
    }

    return true;
}

bool QDltFile::checkFilter(QDltMsg &msg)
{
    if(!filterFlag)
    {
        return true;
    }

    return filterList.checkFilter(msg);
}

QDltFilterList QDltFile::getFilterList() const
{
    return filterList;
}

void QDltFile::setFilterList(QDltFilterList &_filterList)
{
    filterList = _filterList;
}

void QDltFile::clearFilterIndex()
{
    QMutexLocker locker(&mutexQDlt);
    indexFilterBase.clear();
    recomputeEffectiveIndexFilterLocked();

}

void QDltFile::addFilterIndex (int index)
{
    QMutexLocker locker(&mutexQDlt);
    indexFilterBase.append(index);
    // Fast path: avoid aliasing indexFilter with indexFilterBase (which forces a full
    // COW deep-copy of indexFilterBase on the next append) when there are no manual
    // markers to merge in. This keeps live logging appends O(1) amortized.
    if(manualMarkerIndices.isEmpty())
    {
        indexFilter.append(index);
        bumpSearchSnapshotGenerationLocked();
    }
    else
    {
        recomputeEffectiveIndexFilterLocked();
    }
}

#ifdef USECOLOR
    QColor QDltFile::checkMarker(const QDltMsg &msg)
    {
        return filterList.checkMarker(msg);
    }

#else
 QString QDltFile::checkMarker(const QDltMsg &msg)
 {
     return filterList.checkMarker(msg);
 }
#endif


QString QDltFile::getFileName(int num)
{
    QMutexLocker locker(&mutexQDlt);
    if(num<0 || num>=files.size())
        return QString();

    return files[num]->infile.fileName();
}

int QDltFile::getFileMsgNumber(int num) const
{
    QMutexLocker locker(&mutexQDlt);
    if(num<0 || num>=files.size())
        return -1;

    return files[num]->indexAll.size();
}

void QDltFile::close()
{
    /* close file */
    clear();
    // Reset size counters when closing
    totalPayloadSize = 0;
    totalMessageSize = 0;
    totalStorageSize = 0;
}

QByteArray QDltFile::getMsg(int index) const
{
    QMutexLocker locker(&mutexQDlt);
    return getMsgLocked(index);
}

QByteArray QDltFile::getMsgLocked(int index) const
{
    QByteArray buf;
    int num = 0;


    /* check if index is in range */
    if( index < 0 )
    {
        qDebug() << "getMsg: Index is out of range" << __FILE__ << "line" << __LINE__;

        /* return empty data buffer */
        return QByteArray();
    }

    for( num=0; num < files.size(); num++ )
    {
        if(index < files[num]->indexAll.size())
            break;
        else
            index -= files[num]->indexAll.size();
    }

    if(num >= files.size())
    {
     qDebug() << "getMsg: Index is out of range in" << __FILE__ << "line" << __LINE__;
     /* return empty data buffer */
     return QByteArray();
    }

    /* check if file is already opened */
    if(false == files[num]->infile.isOpen())
    {
        /* return empty buffer */
        qDebug() << "getMsg: Infile is not open" << files[num]->infile.fileName() << __FILE__ << "line" << __LINE__;

        /* return empty data buffer */
        return QByteArray();
    }

    QDltFileItem* file = files[num];
    const QDltFileItem* const_file = file;
    qint64 positionForIndex = const_file->indexAll[index];

    /* move to file position selected by index */
    if ( false == file->infile.seek(positionForIndex) )
    {
        qDebug() << "Seek error on " << positionForIndex << file->infile.fileName() << __FILE__ << __LINE__;
        buf.clear();
        return buf;
    }

    /* read DLT message from file */
    if(index == (file->indexAll.size()-1))
    {
        /* last message in file */
        long int cal_index = file->infile.size() - positionForIndex;

        if ( cal_index < 0 )
            qDebug() << "Negativ index " << cal_index << index << "in" << file->infile.fileName() << __LINE__ << "of" << __FILE__;
        else
         buf = file->infile.read(file->infile.size() - positionForIndex);
    }
    else
    {
        /* any other file position */
        long int cal_index = const_file->indexAll[index+1] - positionForIndex;
        if ( cal_index < 0 )
            qDebug() << "Negativ index " << cal_index << index << "in" << __LINE__ << "of" << __FILE__;
        else
         buf = file->infile.read(cal_index);
    }

    /* return DLT message buffer */
    return buf;
}

bool QDltFile::getMsg(int index,QDltMsg &msg)
{
    bool result;
    QDltMsg *cacheMsg;
    bool useCache = false;

    // Detect scan access patterns and avoid cache churn on sequential one-pass workloads.
    if(cacheEnable && !cacheSinglePassBypass)
    {
        mutexQDlt.lock();
        useCache = shouldUseMessageCache(index);
        if(useCache)
        {
            cacheMsg = cache[index];
            if(cacheMsg)
            {
                // load from cache
                msg = *cacheMsg;
                mutexQDlt.unlock();
                return true;
            }
        }
        mutexQDlt.unlock();
    }

    // load message from DLT file
    result = getMsgNoCache(index, msg);
    if(!result)
        return false;

    // store msg in cache
    if(cacheEnable && !cacheSinglePassBypass && useCache && result)
    {
        mutexQDlt.lock();
        const bool admitInsert = shouldAdmitCacheInsertLocked(index);
        if(admitInsert)
        {
            cacheMsg = new QDltMsg();
            *cacheMsg = msg;
            // QCache takes ownership; on failed insert it deletes cacheMsg itself, no cleanup needed here.
            cache.insert(index,cacheMsg);
        }
        mutexQDlt.unlock();
    }

    return result;
}

bool QDltFile::getMsgNoCache(int index, QDltMsg &msg)
{
    QByteArray buffer;
    return getMsgNoCache(index, msg, buffer);
}

bool QDltFile::getMsgNoCache(int index, QDltMsg &msg, QByteArray &buffer)
{
    const int originalIndex = index;
    int num = 0;

    if(index < 0)
    {
        qDebug() << "getMsg: Index is out of range" << __FILE__ << "line" << __LINE__;
        return false;
    }

    // lock before touching files/indexAll, which can mutate concurrently (reload/clear)
    mutexQDlt.lock();

    for(num = 0; num < files.size(); num++)
    {
        if(index < files[num]->indexAll.size())
            break;
        else
            index -= files[num]->indexAll.size();
    }

    if(num >= files.size())
    {
        mutexQDlt.unlock();
        qDebug() << "getMsg: Index is out of range in" << __FILE__ << "line" << __LINE__;
        return false;
    }

    if(false == files[num]->infile.isOpen())
    {
        qDebug() << "getMsg: Infile is not open" << files[num]->infile.fileName() << __FILE__ << "line" << __LINE__;
        mutexQDlt.unlock();
        return false;
    }

    QDltFileItem* file = files[num];
    const QDltFileItem* const_file = file;
    qint64 positionForIndex = const_file->indexAll[index];

    if(false == file->infile.seek(positionForIndex))
    {
        qDebug() << "Seek error on " << positionForIndex << file->infile.fileName() << __FILE__ << __LINE__;
        mutexQDlt.unlock();
        return false;
    }

    qint64 readLength = 0;
    if(index == (file->indexAll.size()-1))
    {
        readLength = file->infile.size() - positionForIndex;
    }
    else
    {
        readLength = const_file->indexAll[index+1] - positionForIndex;
    }

    if(readLength < 0)
    {
        qDebug() << "Negative read length" << readLength << index << "in" << file->infile.fileName() << __LINE__ << "of" << __FILE__;
        mutexQDlt.unlock();
        return false;
    }

    buffer.resize(static_cast<int>(readLength));
    const qint64 bytesRead = file->infile.read(buffer.data(), readLength);
    mutexQDlt.unlock();

    if(bytesRead != readLength)
    {
        if(bytesRead < 0)
            buffer.clear();
        else
            buffer.resize(static_cast<int>(bytesRead));
    }

    if(buffer.isEmpty())
        return false;

    bool result = msg.setMsg(buffer,true,dltv2Support);
    if(!result && !dltv2Support)
        result = msg.setMsg(buffer,true,true);
    msg.setIndex(originalIndex);
    return result;
}

QByteArray QDltFile::getMsg(int index, QFile &reader)
{
    if (index < 0)
        return {};

    QString fileName;
    qint64 position = 0;
    qint64 length = 0;

    {
        QMutexLocker locker(&mutexQDlt);
        int localIndex = index;
        int fileIndex = 0;
        for (; fileIndex < files.size(); ++fileIndex)
        {
            if (localIndex < files[fileIndex]->indexAll.size())
                break;
            localIndex -= files[fileIndex]->indexAll.size();
        }

        if (fileIndex >= files.size())
            return {};

        const QDltFileItem *file = files[fileIndex];
        if (!file->infile.isOpen())
            return {};

        position = file->indexAll[localIndex];
        const qint64 endPosition = (localIndex + 1 < file->indexAll.size())
            ? file->indexAll[localIndex + 1]
            : file->infile.size();
        length = endPosition - position;
        fileName = file->infile.fileName();
    }

    if (length < 0)
        return {};

    if (reader.fileName() != fileName)
    {
        if (reader.isOpen())
            reader.close();
        reader.setFileName(fileName);
        if (!reader.open(QIODevice::ReadOnly))
        {
            // Ensure reader is left in clean state on error
            if (reader.isOpen())
                reader.close();
            return {};
        }
    }

    if (!reader.seek(position))
        return {};

    return reader.read(length);
}

QDltMsgBatch QDltFile::getMsgBatch(int index, QFile &reader, qint64 maxBytes) const
{
    QDltMsgBatch result;
    if (index < 0 || maxBytes <= 0)
        return result;

    QString fileName;
    qint64 batchStartPos = 0;
    qint64 batchEndPos = 0;
    QVector<qint64> offsets; // relative to batchStartPos; last entry is the end sentinel

    {
        QMutexLocker locker(&mutexQDlt);
        int localIndex = index;
        int fileIndex = 0;
        for (; fileIndex < files.size(); ++fileIndex)
        {
            if (localIndex < files[fileIndex]->indexAll.size())
                break;
            localIndex -= files[fileIndex]->indexAll.size();
        }

        if (fileIndex >= files.size())
            return result;

        const QDltFileItem *file = files[fileIndex];
        if (!file->infile.isOpen())
            return result;

        const qint64 fileSize = file->infile.size();
        batchStartPos = file->indexAll[localIndex];
        fileName = file->infile.fileName();

        // Walk forward within this one file, accumulating messages until the byte budget is spent (always at least one message).
        qint64 pos = batchStartPos;
        int li = localIndex;
        while (li < file->indexAll.size())
        {
            const qint64 endPos = (li + 1 < file->indexAll.size()) ? file->indexAll[li + 1] : fileSize;
            const qint64 len = endPos - pos;
            if (len < 0)
                break;

            if (!offsets.isEmpty() && (pos + len - batchStartPos) > maxBytes)
                break;

            offsets.push_back(pos - batchStartPos);
            pos = endPos;
            ++li;

            if ((pos - batchStartPos) >= maxBytes)
                break;
        }
        offsets.push_back(pos - batchStartPos); // end sentinel
        batchEndPos = pos;
    }

    const int count = offsets.size() - 1;
    if (count <= 0)
        return result;

    if (reader.fileName() != fileName || !reader.isOpen())
    {
        if (reader.isOpen())
            reader.close();
        reader.setFileName(fileName);
        if (!reader.open(QIODevice::ReadOnly))
        {
            // Ensure reader is left in clean state on error
            if (reader.isOpen())
                reader.close();
            return result;
        }
    }

    if (!reader.seek(batchStartPos))
        return result;

    result.data = reader.read(batchEndPos - batchStartPos);
    result.startIndex = index;
    result.count = count;
    result.offsets = offsets;
    return result;
}

QByteArray QDltFile::sliceMsgFromBatch(const QDltMsgBatch &batch, int index)
{
    if (!batch.contains(index))
        return {};

    const int i = index - batch.startIndex;
    
    // Validate that both offset entries exist before indexing; public batches can have invalid count/offsets
    if (i < 0 || (i + 1) >= batch.offsets.size())
        return {};
    
    const qint64 off = batch.offsets[i];
    const qint64 len = batch.offsets[i + 1] - off;
    if (len < 0 || off < 0 || (off + len) > batch.data.size())
        return {};

    return batch.data.mid(off, len);
}

bool QDltFile::messageAt(int index, QDltMsg &msg, bool useCache) const
{
    if (useCache)
        return const_cast<QDltFile*>(this)->getMsg(index, msg);

    QByteArray data;
    return const_cast<QDltFile*>(this)->getMsgNoCache(index, msg, data);
}

QByteArray QDltFile::messageBytesAt(int index) const
{
    return getMsg(index);
}

QByteArray QDltFile::getMsgFilter(int index) const
{
    if(filterFlag)
    {
        int msgIndex;
        {
            QMutexLocker locker(&mutexQDlt);
            if(index<0 || index>=indexFilter.size())
            {
                qDebug() << "getMsg: Index is out of range" << __FILE__ << "line" << __LINE__;
                return QByteArray();
            }
            msgIndex = indexFilter[index];
        }
        return getMsg(msgIndex);
    }
    else
    {
        /* check if index is in range */
        if(index<0 || index>=size())
        {
         qDebug() << "getMsg: Index" << index << "is out of range" << size() << __FILE__ << "line" << __LINE__;
         /* return empty data buffer */
         return QByteArray();
        }
        return getMsg(index);
    }
}

int QDltFile::getMsgFilterPos(int index) const
{
    if(filterFlag)
    {
        QMutexLocker locker(&mutexQDlt);
        /* check if index is in range */
        if(index<0 || index>=indexFilter.size())
        {
        //qDebug() << "getMsg: Index is out of range" << __FILE__ << "line" << __LINE__;
        qDebug() << "getMsg: Index" << index << "is out of range" << indexFilter.size() << __FILE__ << "line" << __LINE__;
        /* return invalid */
        return -1;
        }
        return indexFilter[index];
    }
    else {
        /* check if index is in range */
        if(index<0 || index>=size())
        {
         qDebug() << "getMsg: Index is out of range" << __FILE__ << "line" << __LINE__;
        /* return invalid */
        return -1;
        }
        return index;
    }
}

int QDltFile::filteredGlobalIndexAt(int index) const
{
    return getMsgFilterPos(index);
}

void QDltFile::clearFilter()
{
    filterList.clearFilter();
}

void QDltFile::addFilter(QDltFilter *_filter)
{
    filterList.addFilter(_filter);
}

void QDltFile::updateSortedFilter()
{
    filterList.updateSortedFilter();
}

bool QDltFile::isFilter() const
{
    QMutexLocker locker(&mutexQDlt);
    return filterFlag;
}

void QDltFile::enableFilter(bool state)
{
    QMutexLocker locker(&mutexQDlt);
    if(filterFlag == state)
        return;

    filterFlag = state;
    bumpSearchSnapshotGenerationLocked();
}

void QDltFile::enableSortByTime(bool state)
{
    QMutexLocker locker(&mutexQDlt);
    sortByTimeFlag = state;
    if(!manualMarkerIndices.isEmpty())
        recomputeEffectiveIndexFilterLocked();
}

void QDltFile::enableSortByTimestamp(bool state)
{
    QMutexLocker locker(&mutexQDlt);
    sortByTimestampFlag = state;
    if(!manualMarkerIndices.isEmpty())
        recomputeEffectiveIndexFilterLocked();
}

QVector<qint64> QDltFile::getIndexFilter() const
{
    QMutexLocker locker(&mutexQDlt);
    return indexFilter;
}

QVector<qint64> QDltFile::getIndexFilterTail(int startIndex) const
{
    QMutexLocker locker(&mutexQDlt);
    if (startIndex < 0 || startIndex >= indexFilter.size())
        return {};
    return indexFilter.mid(startIndex);
}

void QDltFile::setIndexFilter(QVector<qint64> _indexFilter)
{
    QMutexLocker locker(&mutexQDlt);
    indexFilterBase = std::move(_indexFilter);
    recomputeEffectiveIndexFilterLocked();
}

SearchSnapshot QDltFile::captureSearchSnapshot() const
{
    QMutexLocker locker(&mutexQDlt);

    SearchSnapshot snapshot;
    snapshot.m_generation = searchSnapshotGeneration;
    snapshot.m_fileNames.reserve(files.size());

    QVector<int> fileBaseIndices;
    fileBaseIndices.reserve(files.size());
    QVector<int> fileEndIndices;
    fileEndIndices.reserve(files.size());

    int runningTotal = 0;
    for(int fileIndex = 0; fileIndex < files.size(); ++fileIndex)
    {
        const QDltFileItem *item = files[fileIndex];
        snapshot.m_fileNames.append(item->infile.fileName());
        fileBaseIndices.append(runningTotal);
        runningTotal += item->indexAll.size();
        fileEndIndices.append(runningTotal);
    }

    if(filterFlag)
    {
        snapshot.m_rows.reserve(indexFilter.size());
        for(const qint64 rowIndex : indexFilter)
        {
            const int globalIndex = static_cast<int>(rowIndex);
            const auto endIt = std::upper_bound(fileEndIndices.constBegin(), fileEndIndices.constEnd(), globalIndex);
            if(endIt == fileEndIndices.constEnd())
                continue;

            const int fileIndex = static_cast<int>(std::distance(fileEndIndices.constBegin(), endIt));
            const int localIndex = globalIndex - fileBaseIndices.at(fileIndex);
            const QVector<qint64> &fileIndexAll = files[fileIndex]->indexAll;
            if(localIndex < 0 || localIndex >= fileIndexAll.size())
                continue;

            const qint64 startPos = fileIndexAll.at(localIndex);
            const qint64 endPos = (localIndex + 1 < fileIndexAll.size())
                                  ? fileIndexAll.at(localIndex + 1)
                                  : files[fileIndex]->infile.size();
            const qint64 byteCount = endPos - startPos;
            if(byteCount <= 0)
                continue;

            SearchSnapshotRow row;
            row.messageIndex = globalIndex;
            row.fileIndex = fileIndex;
            row.filePosition = startPos;
            row.byteCount = byteCount;
            snapshot.m_rows.append(row);
        }

        return snapshot;
    }

    snapshot.m_rows.reserve(runningTotal);
    for(int fileIndex = 0; fileIndex < files.size(); ++fileIndex)
    {
        const QVector<qint64> &fileIndexAll = files[fileIndex]->indexAll;
        for(int localIndex = 0; localIndex < fileIndexAll.size(); ++localIndex)
        {
            const qint64 startPos = fileIndexAll.at(localIndex);
            const qint64 endPos = (localIndex + 1 < fileIndexAll.size())
                                  ? fileIndexAll.at(localIndex + 1)
                                  : files[fileIndex]->infile.size();
            const qint64 byteCount = endPos - startPos;
            if(byteCount <= 0)
                continue;

            SearchSnapshotRow row;
            row.messageIndex = fileBaseIndices.at(fileIndex) + localIndex;
            row.fileIndex = fileIndex;
            row.filePosition = startPos;
            row.byteCount = byteCount;
            snapshot.m_rows.append(row);
        }
    }

    return snapshot;
}

bool QDltFile::isSearchSnapshotCurrent(quint64 generation) const
{
    QMutexLocker locker(&mutexQDlt);
    return searchSnapshotGeneration == generation;
}

QVector<qint64> QDltFile::mergeIndexFilterBaseWithMarkers(const QSet<qint64> &markerSet) const
{
    // indexFilterBase comes from the indexer and may be sorted by time or timestamp.
    // Do NOT assume it is sorted by message index. Preserve the base ordering and insert
    // missing markers according to the current sort mode.

    if(markerSet.isEmpty())
        return indexFilterBase;

    // Called under mutexQDlt via recomputeEffectiveIndexFilterLocked(); use lock-free helpers.
    const qint64 maxIdx = static_cast<qint64>(sizeLocked());

    // Fast membership check: which indices are already present in the base filter output.
    QSet<qint64> present;
    present.reserve(indexFilterBase.size());
    for(const auto &idx : indexFilterBase)
        present.insert(idx);

    QVector<qint64> missingMarkers;
    missingMarkers.reserve(markerSet.size());
    for(const auto &manualIdx : markerSet)
    {
        if(manualIdx < 0 || manualIdx >= maxIdx)
            continue;
        if(present.contains(manualIdx))
            continue;
        missingMarkers.append(manualIdx);
    }

    if(missingMarkers.isEmpty())
        return indexFilterBase;

    struct SortKey
    {
        qint64 primary;
        quint32 secondary;
        qint64 index;
    };

    QHash<qint64, SortKey> keyCache;
    keyCache.reserve(indexFilterBase.size() + missingMarkers.size());

    const bool sortByTime = sortByTimeFlag;
    const bool sortByTimestamp = sortByTimestampFlag;

    const auto keyForIndex = [&](qint64 idx) -> SortKey {
        const auto it = keyCache.constFind(idx);
        if(it != keyCache.constEnd())
            return it.value();

        SortKey key{idx, 0u, idx};

        if(idx >= 0 && idx < maxIdx && (sortByTime || sortByTimestamp))
        {
            const QByteArray data = getMsgLocked(static_cast<int>(idx));
            if(!data.isEmpty())
            {
                QDltMsg msg;
                if(msg.setMsg(data, true, dltv2Support))
                {
                    if(sortByTime)
                    {
                        key.primary = static_cast<qint64>(msg.getTime());
                        key.secondary = msg.getMicroseconds();
                    }
                    else
                    {
                        key.primary = static_cast<qint64>(msg.getTimestamp());
                        key.secondary = 0u;
                    }
                    key.index = idx;
                }
            }
        }

        keyCache.insert(idx, key);
        return key;
    };

    const auto lessByCurrentSort = [&](qint64 lhs, qint64 rhs) -> bool {
        const SortKey a = keyForIndex(lhs);
        const SortKey b = keyForIndex(rhs);
        if(a.primary != b.primary)
            return a.primary < b.primary;
        if(a.secondary != b.secondary)
            return a.secondary < b.secondary;
        return a.index < b.index;
    };

    // Sort missing markers once, then merge in a single linear pass.
    std::sort(missingMarkers.begin(), missingMarkers.end(), lessByCurrentSort);

    QVector<qint64> merged;
    merged.reserve(indexFilterBase.size() + missingMarkers.size());

    auto baseIt = indexFilterBase.constBegin();
    auto baseEnd = indexFilterBase.constEnd();
    auto markerIt = missingMarkers.constBegin();
    auto markerEnd = missingMarkers.constEnd();

    while(baseIt != baseEnd && markerIt != markerEnd)
    {
        if(lessByCurrentSort(*markerIt, *baseIt))
            merged.append(*markerIt++);
        else
            merged.append(*baseIt++);
    }

    while(baseIt != baseEnd)
        merged.append(*baseIt++);
    while(markerIt != markerEnd)
        merged.append(*markerIt++);

    return merged;
}

void QDltFile::recomputeEffectiveIndexFilterLocked()
{
    indexFilter = mergeIndexFilterBaseWithMarkers(manualMarkerIndices);
    bumpSearchSnapshotGenerationLocked();
}

void QDltFile::bumpSearchSnapshotGenerationLocked()
{
    ++searchSnapshotGeneration;
}

void QDltFile::recomputeEffectiveIndexFilter()
{
    QMutexLocker locker(&mutexQDlt);
    recomputeEffectiveIndexFilterLocked();
}
bool QDltFile::applyRegExString(const QDltMsg &msg,QString &text)
{

    return filterList.applyRegExString(msg,text);
}

bool QDltFile::applyRegExStringMsg(QDltMsg &msg) const
{    
    return filterList.applyRegExStringMsg(msg);
}

void QDltFile::accumulateMessageSizeLocked(quint32 totalMessageBytes, quint16 dltMessageLength, quint8 htyp)
{
    totalStorageSize += alignedStorageSize(totalMessageBytes);

    const int headerSize = calculateHeaderSize(htyp);
    const int payloadSize = static_cast<int>(dltMessageLength) - headerSize;
    if (dltMessageLength == 0 || payloadSize < 0)
        return; // storage size still counted above; message/payload size unknown for a corrupt header

    totalMessageSize += dltMessageLength;
    totalPayloadSize += static_cast<quint32>(payloadSize);
}

void QDltFile::calculateTotalSizes()
{
    // Get total number of indexed messages
    const int totalMessages = size();
    if (totalMessages == 0) {
        totalStorageSize = 0;
        totalMessageSize = 0;
        totalPayloadSize = 0;
        return;
    }

    // Large enough to cover the largest possible storage header (DLTv2: 14 +
    // up to 255-byte ECU id) plus the DLT protocol header, without reading the
    // full (potentially large) message payload just to compute size statistics.
    static const int kMaxPrefixBytes = 512;

    quint64 storageTotal = 0;
    quint64 messageTotal = 0;
    quint64 payloadTotal = 0;

    // Progress reporting interval for large files
    const int progressInterval = qMax(1, qMin(totalMessages / 20, 10000));
    for (int msgIndex = 0; msgIndex < totalMessages; msgIndex++) {
        // Print progress for large files
        if (totalMessages > 10000 && (msgIndex % progressInterval) == 0) {
            int percentage = (msgIndex * 100) / totalMessages;
            qDebug() << "Caching sizes:" << percentage << "% (" << msgIndex << "/" << totalMessages << ")";
        }

        quint32 storageSize = 0;
        QByteArray prefix;
        if (!messagePrefixAndSizeLocked(msgIndex, kMaxPrefixBytes, storageSize, prefix))
            continue;

        if (prefix.isEmpty() || prefix.size() < 20) {
            storageTotal += alignedStorageSize(storageSize);
            continue;
        }

        // Parse storage header
        const char *data = prefix.constData();
        const int prefixSize = prefix.size();
        const quint8 storageHeaderVersion = static_cast<quint8>(data[3]);
        int storageHeaderSize = 16;
        if (storageHeaderVersion == 2) {
            // DLTv2: storage header size depends on ECU ID length
            if (prefixSize < 14) {
                storageTotal += alignedStorageSize(storageSize);
                continue;
            }
            const quint8 ecuIdLength = static_cast<quint8>(data[13]);
            storageHeaderSize = 14 + ecuIdLength;
        }

        // Validate enough data for DLT header
        if (prefixSize < storageHeaderSize + 4) {
            storageTotal += alignedStorageSize(storageSize);
            continue;
        }

        // Parse DLT protocol header
        const char* dltHeaderData = data + storageHeaderSize;
        const quint8 htyp = static_cast<quint8>(dltHeaderData[0]);
        const quint16 dltMessageLength = (static_cast<quint8>(dltHeaderData[2]) << 8) |
                                         static_cast<quint8>(dltHeaderData[3]);

        // Validate message length against the message's true total byte size
        if (dltMessageLength == 0 ||
            dltMessageLength > (static_cast<int>(storageSize) - storageHeaderSize)) {
            storageTotal += alignedStorageSize(storageSize);
            continue;
        }

        // Calculate header and payload sizes
        const int headerSize = calculateHeaderSize(htyp);
        const int payloadSize = dltMessageLength - headerSize;
        if (payloadSize < 0) {
            storageTotal += alignedStorageSize(storageSize);
            continue;
        }

        storageTotal += alignedStorageSize(storageSize);
        messageTotal += dltMessageLength;
        payloadTotal += static_cast<quint32>(payloadSize);
    }
    if (totalMessages > 10000) {
        qDebug() << "Size caching completed: processed" << totalMessages << "messages";
    }

    totalStorageSize = storageTotal;
    totalMessageSize = messageTotal;
    totalPayloadSize = payloadTotal;
}

bool QDltFile::messagePrefixAndSizeLocked(int index, int maxPrefixBytes, quint32 &storageSize, QByteArray &prefix) const
{
    storageSize = 0;
    prefix.clear();

    if (index < 0)
        return false;

    QMutexLocker locker(&mutexQDlt);

    int num = 0;
    for (; num < files.size(); num++)
    {
        if (index < files[num]->indexAll.size())
            break;
        index -= files[num]->indexAll.size();
    }

    if (num >= files.size())
        return false;

    QDltFileItem *file = files[num];
    if (!file->infile.isOpen())
        return false;

    const qint64 positionForIndex = file->indexAll[index];
    qint64 readLength;
    if (index == (file->indexAll.size() - 1))
        readLength = file->infile.size() - positionForIndex;
    else
        readLength = file->indexAll[index + 1] - positionForIndex;

    if (readLength < 0)
        return false;

    if (!file->infile.seek(positionForIndex))
        return false;

    const qint64 prefixLength = qMin<qint64>(readLength, maxPrefixBytes);
    prefix.resize(static_cast<int>(prefixLength));
    const qint64 bytesRead = file->infile.read(prefix.data(), prefixLength);
    if (bytesRead != prefixLength)
        prefix.resize(static_cast<int>(qMax<qint64>(bytesRead, 0)));

    storageSize = static_cast<quint32>(readLength);
    return true;
}
