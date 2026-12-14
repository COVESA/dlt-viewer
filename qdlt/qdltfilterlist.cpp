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
 * \file qdltfilterlist.cpp
 * For further information see http://www.covesa.global/.
 * @licence end@
 */

#include <regex>
#include <stdlib.h>

#include <QtDebug>
#include <QDir>
#include <QCryptographicHash>

#include "qdltfilterlist.h"


extern "C"
{
#include "dlt_common.h"
}

QDltFilterList::QDltFilterList()
{

}

QDltFilterList::QDltFilterList(const QDltFilterList &other)
{
    *this = other;
}

QDltFilterList::~QDltFilterList()
{
    clearFilter();
}

QDltFilterList& QDltFilterList::operator= (QDltFilterList const& _filterList)
{
    QDltFilter *filter_source,*filter_copy;
    clearFilter();
    for(int numfilter=0;numfilter<_filterList.filters.size();numfilter++)
    {
        filter_copy = new QDltFilter();
        filter_source = _filterList.filters[numfilter];
        *filter_copy = *filter_source;
        filters.append(filter_copy);
    }

    updateSortedFilter();

    return *this;
}

void QDltFilterList::clearFilter()
{
    QDltFilter *filter;

    for(int numfilter=0;numfilter<filters.size();numfilter++)
    {
        filter = filters[numfilter];
        delete filter;
    }
    filters.clear();
    //qDebug() << "clearFilter: Clear filter";
}

bool QDltFilterList::isEmpty()
{
    return filters.isEmpty();
}

void QDltFilterList::addFilter(QDltFilter *_filter)
{
    filters.append(_filter);
    //qDebug() << "addFilter: Add Filter" << _filter->apid << _filter->ctid;
}


#ifdef USECOLOR
QColor QDltFilterList::checkMarker(const QDltMsg &msg)
{
    QDltFilter *filter;

    for(int numfilter=0;numfilter<mfilters.size();numfilter++)
    {
        filter = mfilters[numfilter];

        if(filter->match(msg))
        {
            return filter->filterColour;
        }
    }

    return QColor();
}
#else
QString QDltFilterList::checkMarker(const QDltMsg &msg)
{
    QDltFilter *filter;

    for(int numfilter=0;numfilter<mfilters.size();numfilter++)
    {
        filter = mfilters[numfilter];

        if(filter->match(msg))
        {
            return filter->filterColour;
        }
    }

    return QString("");
}

#endif

const QDltFilter* QDltFilterList::matchMarkerFilter(const QDltMsg &msg) const
{
    QDltFilterMatchCache cache;
    for(int numfilter=0;numfilter<mfilters.size();numfilter++)
    {
        QDltFilter *filter = mfilters[numfilter];
        if(filter->match(msg, cache))
        {
            return filter;
        }
    }

    return nullptr;
}

bool QDltFilterList::applyRegExString(const QDltMsg &msg,QString &text)
{
    QDltFilter *filter;
    bool result = false;

    for(int numfilter=0;numfilter<pfilters.size();numfilter++)
    {
        filter = pfilters[numfilter];

        if(filter->enableFilter && filter->enableRegexSearchReplace && filter->match(msg))
        {
            text.replace(QRegularExpression(filter->regex_search), filter->regex_replace);
            result = true;
        }
    }
    return result;
}

bool QDltFilterList::applyRegExStringMsg(QDltMsg &msg) const
{
    QDltFilter *filter;
    bool result = false;

    for(int numfilter=0;numfilter<pfilters.size();numfilter++)
    {
        filter = pfilters[numfilter];

        if(filter->enableFilter && filter->enableRegexSearchReplace  && filter->match(msg))
        {
            for(int num=0;num<msg.getNumberOfArguments();num++)
            {
                QDltArgument arg;
                msg.getArgument(num,arg);
                if(arg.getTypeInfo()==QDltArgument::DltTypeInfoStrg || arg.getTypeInfo()==QDltArgument::DltTypeInfoUtf8)
                {
                    QString text = arg.getValue().toString();
                    QString replaced = text;
                    replaced.replace(QRegularExpression(filter->regex_search), filter->regex_replace);

                    /* Only report a replacement when the argument text really
                     * changed. The callers re-serialise the message when this
                     * function returns true, and QDltMsg::getMsg() rebuilds the
                     * payload from the arguments only. Reporting a match without
                     * a replacement therefore drops the payload of a message
                     * without arguments, for example a non verbose message. */
                    if(replaced == text)
                        continue;

                    arg.setValue(replaced);
                    msg.removeArgument(num);
                    msg.addArgument(arg,num);

                    result = true;
                }
            }
        }
    }
    return result;
}

bool QDltFilterList::needsDecodedText() const
{
    for(int numfilter = 0; numfilter < filters.size(); numfilter++)
    {
        const QDltFilter *filter = filters[numfilter];
        if(filter->enableFilter && (filter->enableHeader || filter->enablePayload))
        {
            return true;
        }
    }
    return false;
}

bool QDltFilterList::checkFilter(QDltMsg &msg) const
{
    QDltFilter *filter;
    QDltFilterMatchCache cache;
    bool found = false;
    bool filterActivated = false;

    /* If there are no positive filters, or all positive filters
     * are disabled, the default case is to show all messages. Only
     * negative filters will be applied */
    if(pfilters.size())
        filterActivated = true;

    if(filterActivated==false)
        found = true;
    else
        found = false;


    for(int numfilter=0;numfilter<pfilters.size();numfilter++)
    {
        filter = pfilters[numfilter];
        found = filter->match(msg, cache);
        if (found)
          break;
    }

    if (found || filterActivated==false ){
        //we need only to check for negative filters, if the message would be shown! If discarded anyway, there is no need to apply it.
        //if positive filter applied -> check for negative filters
        //if no positive filters are active or no one exists, we need also to filter negatively
        // if the message has been discarded by all positive filters before, we do not need to filter it away a second time

        for(int numfilter=0;numfilter<nfilters.size();numfilter++)
        {
            filter = nfilters[numfilter];
            if (filter->match(msg, cache))
            {
                // a negative filter has matched -> found = false
                found = false;
                break;
            }
        }
      }

    return found;
}

bool QDltFilterList::SaveFilter(QString _filename)
{
    QFile file(_filename);
    if (!file.open(QFile::WriteOnly | QFile::Truncate | QFile::Text))
    {
            return false;
    }

    filename = _filename;

    QXmlStreamWriter xml(&file);

    xml.setAutoFormatting(true);

    xml.writeStartDocument();
    xml.writeStartElement("dltfilter");


    /* Write Filter */
    for(int num = 0; num < filters.size(); num++)
    {
        QDltFilter *filter = filters[num];

        xml.writeStartElement("filter");
        filter->SaveFilterItem(xml);

        xml.writeEndElement(); // filter
    }

    xml.writeEndElement(); // dltfilter
    xml.writeEndDocument();

    file.close();

    return true;
}

QByteArray QDltFilterList::createMD5()
{
    QByteArray data;
    QXmlStreamWriter xml(&data);

    xml.setAutoFormatting(true);

    xml.writeStartDocument();
    xml.writeStartElement("dltfilter");

    /* Write Filter */
    for(int num = 0; num < filters.size(); num++)
    {
        QDltFilter *filter = filters[num];

        xml.writeStartElement("filter");
        filter->SaveFilterItem(xml);

        xml.writeEndElement(); // filter
    }

    xml.writeEndElement(); // dltfilter
    xml.writeEndDocument();

    return QCryptographicHash::hash(data, QCryptographicHash::Md5);
}

bool QDltFilterList::LoadFilter(QString _filename, bool replace){
    QFile file(_filename);

    lastLoadError.clear();

    if (!file.open(QFile::ReadOnly | QFile::Text))
    {
        lastLoadError = file.errorString();

        return false;
    }

    QDltFilter filter;
    QList<QDltFilter*> loadedFilters;

    QXmlStreamReader xml(&file);
    while (!xml.atEnd()) {
          xml.readNext();

          if(xml.isStartElement())
          {

              if(xml.name() == QString("filter"))
              {
                  filter.clear();
              }
              filter.LoadFilterItem(xml);
          }
          if(xml.isEndElement())
          {
              if(xml.name() == QString("filter"))
              {
                    QDltFilter *filter_new = new QDltFilter();
                    *filter_new = filter;
                    loadedFilters.append(filter_new);
              }

          }
    }
    if (xml.hasError())
    {
     lastLoadError = QString("%1 (line %2, column %3)")
         .arg(xml.errorString())
         .arg(xml.lineNumber())
         .arg(xml.columnNumber());

     qDebug() << "Error in processing filter file" << _filename << xml.errorString();

     for (int numfilter = 0; numfilter < loadedFilters.size(); ++numfilter)
     {
         delete loadedFilters[numfilter];
     }

     file.close();
     return false;
    }

    file.close();

    /* Compile the regular expressions of the newly loaded filters only.
     * QDltFilter::match() uses the compiled QRegularExpression objects
     * (payloadRegularExpression, headerRegularExpression, ...) rather than
     * the raw QString fields. Without compiling them, the enableRegexp_*
     * flags loaded from the .dlf file have no effect. The command line
     * tools (DltFileExporter / QDltExporter) rely on this compilation,
     * the GUI compiles the filters again after they have been added to the
     * project (MainWindow::filterUpdate). The filters that are already in
     * the list were compiled when they were loaded or edited, so they are
     * not compiled again when filters are appended.
     *
     * An enabled regular expression that does not compile never matches, so
     * a positive filter would drop every message and a negative filter would
     * pass every message. Fail the load instead of applying such a filter.
     * Only a field that match() really uses, i.e. one with both the field
     * switch and the regexp switch set, can fail: a pattern of a field whose
     * switch is off never reaches match() and is ignored. */
    for (int numfilter = 0; numfilter < loadedFilters.size(); ++numfilter)
    {
        QDltFilter *loadedFilter = loadedFilters[numfilter];

        if((loadedFilter->enableApid && loadedFilter->enableRegexp_Appid)
           || (loadedFilter->enableCtid && loadedFilter->enableRegexp_Context)
           || (loadedFilter->enableHeader && loadedFilter->enableRegexp_Header)
           || (loadedFilter->enablePayload && loadedFilter->enableRegexp_Payload))
        {
            if(!loadedFilter->compileRegexps())
            {
                lastLoadError = QString("Invalid regular expression in filter \"%1\": %2")
                                    .arg(loadedFilter->name, loadedFilter->regexpError());

                for (int numLoadedFilter = 0; numLoadedFilter < loadedFilters.size(); ++numLoadedFilter)
                {
                    delete loadedFilters[numLoadedFilter];
                }

                return false;
            }
        }
    }

    if(replace)
        clearFilter();

    for (int numfilter = 0; numfilter < loadedFilters.size(); ++numfilter)
    {
        filters.append(loadedFilters[numfilter]);
    }

    filename = _filename; // filename is a private member

    /* update sorted filter list immediately after loading new filter */
    updateSortedFilter();

    return true;
}

void QDltFilterList::updateSortedFilter()
{
    mfilters.clear();
    pfilters.clear();
    nfilters.clear();

    QDltFilter *filter;

    for(int numfilter=0;numfilter<filters.size();numfilter++)
    {
        filter = filters[numfilter];

        if(filter->isMarker() && filter->enableFilter)
        {
            /* add to marker list */
            mfilters.append(filter);
        }

        if(filter->isPositive() && filter->enableFilter)
        {
            /* add to positive list */
            pfilters.append(filter);
        }

        if(filter->isNegative() && filter->enableFilter)
        {
            /* add to negative list */
            nfilters.append(filter);
        }
    }

}
