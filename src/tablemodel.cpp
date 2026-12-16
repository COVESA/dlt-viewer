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
 * \file treemodel.cpp
 * For further information see http://www.covesa.global/.
 * @licence end@
 */

#include <QtGui>
#include <QApplication>
#include <qmessagebox.h>

#include "tablemodel.h"
#include "fieldnames.h"
#include "dltuiutils.h"
#include "dlt_protocol.h"
#include "qdltoptmanager.h"
#include "indexservice.h"
#include "qdltfileprojection.h"

CTableModel::CTableModel(const QString & /*data*/, QObject *parent)
     : QAbstractTableModel(parent)
 {
     qfile = NULL;
     project = NULL;
     pluginManager = NULL;
     lastSearchIndex = -1;
     emptyForceFlag = false;
     loggingOnlyMode = false;
     searchhit = -1;
     m_lastKnownRowCount = -1;
     m_lastKnownColumnCount = -1;
 }

 CTableModel::~CTableModel()
 {

 }

 int CTableModel::columnCount(const QModelIndex & /*parent*/) const
 {
     if (!project || !project->settings)
         return DLT_VIEWER_COLUMN_COUNT;
     return DLT_VIEWER_COLUMN_COUNT+project->settings->showArguments;
 }


 QVariant CTableModel::data(const QModelIndex &index, int role) const
 {
     if (!index.isValid())
     {
         return QVariant();
     }

     if (index.row() >= qfile->sizeFilter() && index.row()<0)
     {
         return QVariant();
     }

     if (loggingOnlyMode) {
         if ((role == Qt::DisplayRole) && (index.column() == FieldNames::Payload))
            return QString("Logging only Mode! Disable in Project Settings!");
         else
            return QVariant();
     }

     if (role == Qt::TextAlignmentRole)
     {
         return FieldNames::getColumnAlignment((FieldNames::Fields)index.column(),project->settings);
     }

    const int filterposindex = resolveGlobalIndexForRow(index.row());
    if (filterposindex < 0)
    {
        return QVariant();
    }

     std::optional<QDltMsg> msg;
     QDltMsg omsg;
     const bool decodeEnabled = QDltSettingsManager::getInstance()->value("startup/pluginsEnabled", true).toBool();
     const int triggeredByUser = !QDltOptManager::getInstance()->issilentMode();
     const std::uint64_t pipelineGeneration = pluginManager ? pluginManager->decodePipelineGeneration() : 0;

    // Reuse the last decoded row across the multiple roles/columns Qt requests
    // per paint pass instead of re-entering the shared, mutex-protected cache.
    if (m_lastRowCacheValid &&
        m_lastRowCacheGlobalIndex == filterposindex &&
        m_lastRowCacheDecodeEnabled == decodeEnabled &&
        m_lastRowCacheTriggeredByUser == triggeredByUser &&
        m_lastRowCachePipelineGeneration == pipelineGeneration)
    {
        msg = std::make_optional(m_lastRowCacheMsg);
    }
    else if (m_decodeCacheService && m_decodeCacheService->message(qfile,
                                     pluginManager,
                                     filterposindex,
                                     decodeEnabled,
                                     triggeredByUser,
                                     omsg,
                                     true)) {
         msg = std::make_optional(omsg);
         m_lastRowCacheGlobalIndex = filterposindex;
         m_lastRowCacheDecodeEnabled = decodeEnabled;
         m_lastRowCacheTriggeredByUser = triggeredByUser;
         m_lastRowCachePipelineGeneration = pipelineGeneration;
         m_lastRowCacheMsg = omsg;
         m_lastRowCacheValid = true;
     }

     if (role == Qt::DisplayRole)
     {
       if (!msg.has_value())
       {
         if(index.column() == FieldNames::Index)
         {
             return QString("%1").arg(filterposindex);
         }
         else if(index.column() == FieldNames::Payload)
         {
             qDebug() << "Corrupted message at index" << index.row();
             return QString("!!CORRUPTED MESSAGE!!");
         }
         return QVariant();
       }

         QString visu_data;
         switch(index.column())
         {
         case FieldNames::Index:
             /* display index */
             return QString("%L1").arg(filterposindex);
         case FieldNames::Time:
             if( project->settings->automaticTimeSettings == 0 )
                return QString("%1.%2").arg(msg->getGmTimeWithOffsetString(project->settings->utcOffset,project->settings->dst)).arg(msg->getMicroseconds(),6,10,QLatin1Char('0'));
             else
                return QString("%1.%2").arg(msg->getTimeString()).arg(msg->getMicroseconds(),6,10,QLatin1Char('0'));
         case FieldNames::TimeStamp:
             return QString("%1.%2").arg(msg->getTimestamp()/10000).arg(msg->getTimestamp()%10000,4,10,QLatin1Char('0'));
         case FieldNames::Counter:
             return QString("%1").arg(msg->getMessageCounter());
         case FieldNames::EcuId:
             return msg->getEcuid();
         case FieldNames::AppId:
             switch(project->settings->showApIdDesc)
             {
             case 0:
                return msg->getApid();
                 break;
             case 1:
                   for(int num = 0; num < project->ecu->topLevelItemCount (); num++)
                    {
                     EcuItem *ecuitem = (EcuItem*)project->ecu->topLevelItem(num);
                     if(!ecuitem) continue;
                     for(int numapp = 0; numapp < ecuitem->childCount(); numapp++)
                     {
                         ApplicationItem * appitem = (ApplicationItem *) ecuitem->child(numapp);
                         if(appitem && appitem->id == msg->getApid() && !appitem->description.isEmpty())
                         {
                            return appitem->description;
                         }
                     }
                    }
                   return QString("Apid: %1 (No description)").arg(msg->getApid());
                 break;
              default:
                 return msg->getApid();
             }
         case FieldNames::ContextId:
             switch(project->settings->showCtIdDesc)
             {
             case 0:
                 return msg->getCtid();
                 break;
             case 1:
                   for(int num = 0; num < project->ecu->topLevelItemCount (); num++)
                    {
                     EcuItem *ecuitem = (EcuItem*)project->ecu->topLevelItem(num);
                     if(!ecuitem) continue;
                     for(int numapp = 0; numapp < ecuitem->childCount(); numapp++)
                     {
                         ApplicationItem * appitem = (ApplicationItem *) ecuitem->child(numapp);
                         if(appitem && appitem->id == msg->getApid())
                         {
                             for(int numcontext = 0; numcontext < appitem->childCount(); numcontext++)
                             {
                                 ContextItem * conitem = (ContextItem *) appitem->child(numcontext);
                                 if(conitem && conitem->id == msg->getCtid() && !conitem->description.isEmpty())
                                 {
                                    return conitem->description;
                                 }
                             }
                         }
                     }
                    }
                   return  QString("Ctid: %1 (No description)").arg(msg->getCtid());
                 break;
              default:
                 return msg->getCtid();
             }
         case FieldNames::SessionId:
             switch(project->settings->showSessionName){
             case 0:
                 return QString("%1").arg(msg->getSessionid());
                 break;
             case 1:
                 if(!msg->getSessionName().isEmpty())
                 {
                    return msg->getSessionName();
                 }
                else
                 {
                    return QString("%1").arg(msg->getSessionid());
                 }
                 break;
              default:
                 return QString("%1").arg(msg->getSessionid());
             }
         case FieldNames::Type:
             return msg->getTypeString();
         case FieldNames::Subtype:
             return msg->getSubtypeString();
         case FieldNames::Mode:
             return msg->getModeString();
         case FieldNames::ArgCount:
             return QString("%1").arg(msg->getNumberOfArguments());
         case FieldNames::Payload:
             /* display payload */
             visu_data = msg->toStringPayload().simplified().remove(QChar::Null);
             if(qfile) qfile->applyRegExString(*msg,visu_data);
             /*if((QDltSettingsManager::getInstance()->value("startup/filtersEnabled", true).toBool()))
             {
                 for(int num = 0; num < project->filter->topLevelItemCount (); num++) {
                     FilterItem *item = (FilterItem*)project->filter->topLevelItem(num);
                     if(item->checkState(0) == Qt::Checked && item->filter.enableRegexSearchReplace) {
                         visu_data.replace(QRegularExpression(item->filter.regex_search), item->filter.regex_replace);
                     }
                 }
             }*/

             /* limit size of string to 1000 characters to speed up scrolling */
             if(visu_data.size()>1000)
             {
                visu_data = visu_data.mid(0,1000);
             }

             return visu_data;
         case FieldNames::MessageId:
             return QString::asprintf(project->settings->msgIdFormat.toUtf8(), msg->getMessageId());
         default:
             if (index.column()>=FieldNames::Arg0)
             {
                 int col=index.column()-FieldNames::Arg0; //arguments a zero based
                 QDltArgument arg;
                 if (msg->getArgument(col,arg))
                 {
                     return arg.toString();
                 }
                 else
                 {
                  return QString(" - ");
                 }

             }
         }
     }

     if ( role == Qt::ForegroundRole )
     {
         /* Calculate background color and find optimal foreground color */
         return QBrush(DltUiUtils::optimalTextColor(getMsgBackgroundColor(msg, index.row(),filterposindex)));
     }

     if ( role == Qt::BackgroundRole )
     {
         /* Calculate background color */
         return QBrush(getMsgBackgroundColor(msg, index.row(),filterposindex));
     }

    if ( role == Qt::ToolTipRole )
    {
        if (!msg.has_value())
        {
            return QString("!!CORRUPTED MESSAGE!!");
        }

        QString visu_data = msg->toStringPayload().simplified().remove(QChar::Null);
        if((QDltSettingsManager::getInstance()->value("startup/filtersEnabled", true).toBool()))
        {
            auto applyRegexReplace = [&visu_data](QTreeWidgetItem *treeItem) {
                if(treeItem->type() == filtergroup_type)
                    return;
                FilterItem *item = static_cast<FilterItem*>(treeItem);
                if(item->checkState(0) == Qt::Checked && item->filter.enableRegexSearchReplace) {
                    visu_data.replace(QRegularExpression(item->filter.regex_search), item->filter.regex_replace);
                }
            };
            for(int num = 0; num < project->filter->topLevelItemCount (); num++) {
                QTreeWidgetItem *topItem = project->filter->topLevelItem(num);
                if(topItem->type() == filtergroup_type)
                {
                    for(int c = 0; c < topItem->childCount(); c++)
                        applyRegexReplace(topItem->child(c));
                }
                else
                {
                    applyRegexReplace(topItem);
                }
            }
        }

        return visu_data;
    }

     return QVariant();
 }

QVariant CTableModel::headerData(int section, Qt::Orientation orientation,
                                int role) const
{    
    if (orientation == Qt::Horizontal)
    {
        switch (role)
        {
        case Qt::DisplayRole:
            return FieldNames::getName((FieldNames::Fields)section, project->settings);
        case Qt::TextAlignmentRole:
            {
            /*switch(section)
                {
                 //case FieldNames::Payload: return QVariant(Qt::AlignRight  | Qt::AlignVCenter);
                default:
                }*/
            return FieldNames::getColumnAlignment((FieldNames::Fields)section,project->settings);
            }
         default:
            break;
        }
    }

    return QVariant();
}

 int CTableModel::rowCount(const QModelIndex & /*parent*/) const
 {
     if(true == emptyForceFlag)
         return 0;
     else if(true == loggingOnlyMode)
         return 1;
     else
         return qfile->sizeFilter();
 }

 void CTableModel::modelChanged()
 {
     const int previousRowCount = (m_lastKnownRowCount < 0) ? 0 : m_lastKnownRowCount;
     const int currentRowCount = rowCount();
     const int currentColumnCount = columnCount();
     const bool firstModelNotification = (m_lastKnownColumnCount < 0);
     const bool structuralInvalidation = firstModelNotification ||
                                         (m_lastKnownColumnCount != currentColumnCount) ||
                                         (previousRowCount != currentRowCount);

     /* last search index must be deleted because model changed */
     lastSearchIndex = -1;

    // Invalidate row-dependent caches because row count alone is not a valid cache identity.
     invalidateMessageCaches(true);

     if (structuralInvalidation)
     {
         beginResetModel();
         endResetModel();
     }
     else
     {
         notifyModelDelta(currentRowCount, currentColumnCount);
     }

     m_lastKnownRowCount = currentRowCount;
     m_lastKnownColumnCount = currentColumnCount;
 }

 void CTableModel::refreshVisualData()
 {
    notifyModelDelta(rowCount(), columnCount());
 }

 void CTableModel::liveDataAppended()
 {
     const int previousRowCount = (m_lastKnownRowCount < 0) ? 0 : m_lastKnownRowCount;
     const int currentRowCount = rowCount();
     const int currentColumnCount = columnCount();
     const bool firstModelNotification = (m_lastKnownColumnCount < 0);

     /* last search index must be deleted because model changed */
     lastSearchIndex = -1;

    // Projection cache is extended incrementally in resolveGlobalIndexForRow() instead of being
    // cleared here, so scrolling/selecting during live logging doesn't pay a full rebuild per tick.

     if(firstModelNotification || m_lastKnownColumnCount != currentColumnCount || currentRowCount < previousRowCount)
     {
         if (m_decodeCacheService)
             m_decodeCacheService->clearForFile(qfile);
         beginResetModel();
         endResetModel();
     }
    else
    {
        if(currentRowCount != previousRowCount)
        {
            emit layoutChanged();
        }
        else
        {
            notifyModelDelta(currentRowCount, currentColumnCount);
        }
    }

     m_lastKnownRowCount = currentRowCount;
     m_lastKnownColumnCount = currentColumnCount;
 }

void CTableModel::invalidateMessageCaches(bool clearDecodedMessages)
{
    m_filteredProjectionCache.clear();
    m_lastRowCacheValid = false;

    if (clearDecodedMessages && m_decodeCacheService)
        m_decodeCacheService->clearForFile(qfile);
}

void CTableModel::notifyModelDelta(int currentRowCount, int currentColumnCount)
{
    if (currentRowCount > 0 && currentColumnCount > 0)
    {
        const QModelIndex topLeft = index(0, 0);
        const QModelIndex bottomRight = index(currentRowCount - 1, currentColumnCount - 1);
        emit dataChanged(topLeft, bottomRight);
    }
}

int CTableModel::resolveGlobalIndexForRow(int row) const
{
    if (!qfile || row < 0)
        return -1;
    // Filter is OFF
    if (!qfile->isFilter())
    {
        if (row >= qfile->size())
            return -1;
        return row;
    }
    // Filter is ON
    const auto currentFilterSize = static_cast<std::vector<int>::size_type>(qfile->sizeFilter());
    if (m_filteredProjectionCache.size() != currentFilterSize)
    {
        // Live logging only ever appends to the filtered index (manual markers, the one case
        // that can reorder it, are forced empty while live logging is active), so extend the
        // existing snapshot instead of paying a full O(n) rebuild on every redraw tick.
        bool extended = false;
        if (currentFilterSize > m_filteredProjectionCache.size() && !m_filteredProjectionCache.empty())
        {
            const auto oldSize = m_filteredProjectionCache.size();
            const QVector<qint64> filterTail = qfile->getIndexFilterTail(static_cast<int>(oldSize) - 1);
            const auto expectedTailSize = currentFilterSize - oldSize + 1;
            if (static_cast<std::vector<int>::size_type>(filterTail.size()) == expectedTailSize
                && filterTail.front() == m_filteredProjectionCache.back())
            {
                m_filteredProjectionCache.reserve(currentFilterSize);
                for (auto i = std::size_t{1}; i < filterTail.size(); ++i)
                    m_filteredProjectionCache.push_back(static_cast<int>(filterTail.at(static_cast<int>(i))));
                extended = true;
            }
        }

        if (!extended)
        {
            CIndexService indexService;
            m_filteredProjectionCache =
                indexService.snapshotProjection(buildActiveFilteredProjection(qfile));
        }
    }

    if (static_cast<std::vector<int>::size_type>(row) < m_filteredProjectionCache.size())
        return m_filteredProjectionCache.at(row);

    return -1;
}

int CTableModel::setManualMarker(QList<unsigned long int> selectedRows, QColor hlcolor) //used in mainwindow
{
manualMarkerColor = hlcolor;
this->selectedMarkerRows = selectedRows;
return 0;
}

int CTableModel::setMarker(long int lineindex, QColor hlcolor)
{
  searchhit_higlightColor = hlcolor;
  searchhit = lineindex;
  return 0;
}

QColor CTableModel::searchBackgroundColor() const
{
    QString color = QDltSettingsManager::getInstance()->value("other/searchResultColor", QString("#00AAFF")).toString();
    QColor hlColor(color);
    return hlColor;
}

void CHtmlDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    QStyleOptionViewItem optionV4 = option;
    initStyleOption(&optionV4, index);

    QStyle *style = optionV4.widget? optionV4.widget->style() : QApplication::style();

    QTextDocument doc;
    doc.setHtml(optionV4.text);

    /// Painting item without text
    optionV4.text = QString();
    style->drawControl(QStyle::CE_ItemViewItem, &optionV4, painter);

    QAbstractTextDocumentLayout::PaintContext ctx;

    // Highlighting text if item is selected
    if (optionV4.state & QStyle::State_Selected)
        ctx.palette.setColor(QPalette::Text, optionV4.palette.color(QPalette::Active, QPalette::HighlightedText));

    QRect textRect = style->subElementRect(QStyle::SE_ItemViewItemText, &optionV4);
    painter->save();
    painter->translate(textRect.topLeft());
    painter->setClipRect(textRect.translated(-textRect.topLeft()));
    doc.documentLayout()->draw(painter, ctx);
    painter->restore();

}

QSize CHtmlDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    QStyleOptionViewItem optionV4 = option;
    initStyleOption(&optionV4, index);

    QTextDocument doc;
    doc.setHtml(optionV4.text);
    doc.setTextWidth(optionV4.rect.width());
    return QSize(doc.idealWidth(), doc.size().height());
}

QColor CTableModel::getMsgBackgroundColor(const std::optional<QDltMsg>& msg, int index, long int filterposindex) const
{
    /* first check manual markers with highest priority */
    if ( selectedMarkerRows.contains(filterposindex) )
    {
      return manualMarkerColor;
    }

    if (!msg.has_value())
    {
        return QColor(1, 2, 3);
    }

    /* get check marker color */
    if(QColor color = qfile->checkMarker(*msg); color.isValid())
    {
       /* Valid marker found, use background color as defined in marker */
       return color;
    }

    if(lastSearchIndex != -1 && filterposindex == resolveGlobalIndexForRow(lastSearchIndex))
    {
        return searchBackgroundColor();
    }
    if ( searchhit > -1 && searchhit == index )
    {
      return searchhit_higlightColor;
    }
    if(project->settings->autoMarkFatalError && ( msg->getSubtypeString() == "error" || msg->getSubtypeString() == "fatal") )
    {
       /* If automark error is enabled, set red as background color */
       return QColor(255,0,0);
    }
    if(project->settings->autoMarkWarn && msg->getSubtypeString() == "warn")
    {
       /* If automark warning is enabled, set red as background color */
       return QColor(255,255,0);
    }
    if(project->settings->autoMarkMarker && msg->getType()==QDltMsg::DltTypeControl &&
        msg->getSubtype()==QDltMsg::DltControlResponse && msg->getCtrlServiceId() == DLT_SERVICE_ID_MARKER)
    {
        /* If automark marker is enabled, set green as background color */
       return QColor(0,255,0);
    }


    /* default return white background color */
    QColor brushColor = QColor(255,255,255);

    if (QDltSettingsManager::UI_Colour::UI_Dark == QDltSettingsManager::getInstance()->uiColour)
    {
        brushColor = QColor(31,31,31);
    }

    return brushColor; // this is the default background color
}

QString CTableModel::getToolTipForFields(FieldNames::Fields cn)
{
    switch(cn){
    case(FieldNames::Time): return "Detailed representation of time and date when the log entry was recorded";
    case(FieldNames::TimeStamp): return "Displays the time when the log message was generated";
    default: return "";
    }
}

bool CTableModel::eventFilter(QObject *obj, QEvent *event) {
    if(event->type() == QEvent::Enter || event->type() == QEvent::Leave){
        QHeaderView *header = qobject_cast<QHeaderView*>(obj);
        if(header){
            QPoint pos = QCursor::pos();
            pos = header->mapFromGlobal(pos);
            header->setMouseTracking(true);
            int index = header->logicalIndexAt(pos);
            QString toolTipText;
            switch(index){
            case 1:
                toolTipText = getToolTipForFields(FieldNames::Time);
                break;
            case 2:
                toolTipText = getToolTipForFields(FieldNames::TimeStamp);
                break;
            default:
                toolTipText = "";
            }
            if(!toolTipText.isEmpty()){
                QToolTip::showText(QCursor::pos(), toolTipText, header);
            } else {
                QToolTip::hideText();
            }
        }
    }
    return QObject::eventFilter(obj,event);
}
