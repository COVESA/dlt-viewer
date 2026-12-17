#include <mainwindow.h>
#include <filespliting.h>

#include "qmessagebox.h"
#include <QApplication>
#include <QDialog>
#include <QFileDialog>
#include <QProgressDialog>
#include <QRegularExpression>
#include <qboxlayout.h>
#include <qlabel.h>
#include <qlineedit.h>
#include <qpushbutton.h>

FileSpliting::FileSpliting(QWidget *parent)
    : QWidget(parent){

}

void FileSpliting::setFile(QFile *file)
{
    m_file = file;
}


//The function is triggered when Split DLT File is clicked which is under File Menu.
//A dialog box asking for the splitting size is opened where the user can specify the size in MB or GB.
//The size is casted toqint64 and them parsed to splitOutputFile function.
//The destination path can also be selected by user which will also be parsend to splitOutFile function.

void FileSpliting::splitDLTFile_triggered(QStringList path){
    qDebug() << "Split File Triggered";

    if (m_file == nullptr) {
        QMessageBox::warning(this, "DLT Viewer", "No DLT file opened");
        return;
    }

    if (path.isEmpty() || path.first().isEmpty()) {
        QMessageBox::warning(this, "DLT Viewer", "No DLT file opened");
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle("Enter Split Size");

    QLabel *sizeLabel = new QLabel("Size (number):");
    QLineEdit *sizeEdit = new QLineEdit();
    sizeEdit->setValidator(new QDoubleValidator(0, 999999, 2, this)); // Accepts decimal input

    QLabel *unitLabel = new QLabel("Unit:");
    QComboBox *unitCombo = new QComboBox();
    unitCombo->addItem("MB");
    unitCombo->addItem("GB");

    QPushButton *okButton = new QPushButton("OK");
    QPushButton *cancelButton = new QPushButton("Cancel");

    QHBoxLayout *inputLayout = new QHBoxLayout();
    inputLayout->addWidget(sizeLabel);
    inputLayout->addWidget(sizeEdit);
    inputLayout->addWidget(unitLabel);
    inputLayout->addWidget(unitCombo);

    QHBoxLayout *buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();
    buttonLayout->addWidget(okButton);
    buttonLayout->addWidget(cancelButton);

    QVBoxLayout *mainLayout = new QVBoxLayout();
    mainLayout->addLayout(inputLayout);
    mainLayout->addLayout(buttonLayout);
    dialog.setLayout(mainLayout);

    connect(okButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(cancelButton, &QPushButton::clicked, &dialog, &QDialog::reject);

    if (dialog.exec() == QDialog::Accepted) {
        const QString sizeText = sizeEdit->text().trimmed();
        double sizeValue = sizeText.toDouble();

        if (sizeText.isEmpty() || sizeValue <= 0.0) {
            QMessageBox::warning(this, "Invalid Split Size", "Please enter a valid split size greater than 0.");
            return;
        }

        QString sizeUnit = unitCombo->currentText();

        qint64 multiplier = 1;
        if (sizeUnit == "MB") multiplier = 1024LL * 1024;
        else if (sizeUnit == "GB") multiplier = 1024LL * 1024 * 1024;

        qint64 maxChunkSizeBytes = static_cast<qint64>(sizeValue * multiplier);

               //FileSaveDialog Implementation
        QString folderPath = QFileDialog::getExistingDirectory(
            this,
            "Select Folder to Save Split Files",
            QDir::homePath(),
            QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks
            );

        if (folderPath.isEmpty()) {
            QMessageBox::warning(this, "No Folder Selected", "Split operation canceled.");
            return;
        }

        splitOutputFile(path,maxChunkSizeBytes, folderPath);
    }
}

//The outputfile (i.e) DLT File is opened in ReadOnly mode and splitted on basis of requirement given by the user.
//If the same files are splitted twice the olde files will be deleted.
//chunk carry is done to avoid data loss
void FileSpliting::splitOutputFile(QStringList filePath,qint64 maxChunkSizeBytes, const QString &destinationFolder){

    if (m_file == nullptr) {
        qWarning() << "No input file available for splitting";
        return;
    }

    if (filePath.isEmpty() || filePath.first().isEmpty()) {
        QMessageBox::warning(this, "DLT Viewer", "No DLT file opened");
        return;
    }

    if (!m_file->isOpen()) {
        qWarning() << "Failed to open Output File for File Splitting";
        return;
    }

    QString fullPath = filePath[0];

    QFileInfo fileInfo(fullPath);
    QString baseName = fileInfo.completeBaseName();
    QString extension = fileInfo.completeSuffix(); // keep the source type (.dlt, .mf4, ...)
    if (extension.isEmpty())
        extension = "dlt";

    // Escape glob characters of the base name and only match "<base>_<number>.<ext>" so unrelated files are never deleted
    QString escapedBase = baseName;
    escapedBase.replace(QRegularExpression("([*?\\[\\]])"), "[\\1]");
    QDir dir(destinationFolder);
    const QRegularExpression splitNameRe(QString("^%1_\\d+\\.%2$")
                                             .arg(QRegularExpression::escape(baseName), QRegularExpression::escape(extension)));
    const QString pattern = QString("%1_*.%2").arg(escapedBase, extension);
    const QString sourceCanonical = QFileInfo(m_file->fileName()).canonicalFilePath();
    QStringList oldFiles;
    for (const QString &file : dir.entryList(QStringList() << pattern, QDir::Files)) {
        if (splitNameRe.match(file).hasMatch() && QFileInfo(dir.filePath(file)).canonicalFilePath() != sourceCanonical)
            oldFiles << file;
    }
    if (!oldFiles.isEmpty()) {
        const auto answer = QMessageBox::question(this, "DLT Viewer",
            QString("%1 existing split file(s) matching \"%2_<n>.%3\" in the destination folder will be deleted. Continue?")
                .arg(oldFiles.size()).arg(baseName, extension),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) {
            m_file->close();
            return;
        }
    }
    for (const QString &file : oldFiles) {
        QString fullFilePath = dir.filePath(file);
        if (QFile::remove(fullFilePath)) {
            qDebug() << "Deleted old split:" << QDir::toNativeSeparators(fullFilePath);
        } else {
            qWarning() << "Failed to delete:" << fullFilePath;
        }
    }

    int fileIndex = 1;
    qint64 accumulatedSize = 0;
    QByteArray buffer;
        qint64 processedBytes = 0;

        const qint64 totalBytes = m_file->size();
        QProgressDialog progressDialog("Splitting DLT file...", QString(), 0, 100, this);
        progressDialog.setWindowTitle("DLT Viewer");
        progressDialog.setCancelButton(nullptr);
        progressDialog.setWindowModality(Qt::ApplicationModal);
        progressDialog.setMinimumDuration(0);
        progressDialog.setValue(0);
        progressDialog.show();
        QApplication::processEvents();

           // Reset to start
    if (!m_file->seek(0)) {
        progressDialog.close();
        QMessageBox::warning(this, "DLT Viewer", "Split failed: cannot read the log file.");
        m_file->close();
        return;
    }

    static const QByteArray storageMagic("DLT\x01", 4);
    static const int storageHeaderSize = static_cast<int>(sizeof(DltStorageHeader));
    // Logs created in stream input mode contain no storage headers
    const bool hasStorageHeader = (m_file->peek(storageMagic.size()) == storageMagic);
    QString errorText;

    while (!m_file->atEnd()) {
        const qint64 messageStart = m_file->pos();
        QByteArray storage;
        if (hasStorageHeader) {
            // Each record: storage header, then the standard header whose bytes 2-3 hold the big-endian message length
            storage = m_file->read(storageHeaderSize);
            if (storage.size() < storageHeaderSize || !storage.startsWith(storageMagic)) {
                errorText = QString("Invalid or incomplete storage header at byte offset %1.").arg(messageStart);
                break;
            }
        }

        QByteArray header = m_file->read(4);
        if (header.size() < 4) {
            errorText = QString("Incomplete message header at byte offset %1.").arg(messageStart);
            break;
        }

        const int stdLen = (static_cast<quint8>(header[2]) << 8) | static_cast<quint8>(header[3]);
        if (stdLen < 4) {
            errorText = QString("Invalid message length at byte offset %1.").arg(messageStart);
            break;
        }

        if (m_file->bytesAvailable() < static_cast<qint64>(stdLen - 4)) {
            errorText = QString("File ends in the middle of the message at byte offset %1.").arg(messageStart);
            break;
        }

        QByteArray payload = m_file->read(stdLen - 4);
        QByteArray completeMessage = storage + header + payload;
        processedBytes += completeMessage.size();

               // Check if adding this message exceeds current chunk size
        if (accumulatedSize + completeMessage.size() > maxChunkSizeBytes && !buffer.isEmpty()) {
            // Write buffer to new file
            QString outputFileName = QString("%1/%2_%3.%4")
                                         .arg(destinationFolder)
                                         .arg(baseName)
                                         .arg(fileIndex++)
                                         .arg(extension);

            QFile output(outputFileName);
            if (output.open(QIODevice::WriteOnly)) {
                output.write(buffer);
                output.close();
                qDebug() << "Written split:" << QDir::toNativeSeparators(outputFileName);
            } else {
                qWarning() << "Failed to create" << outputFileName;
                errorText = QString("Cannot create file %1.").arg(QDir::toNativeSeparators(outputFileName));
                buffer.clear();
                break;
            }

                   // Reset buffer
            buffer.clear();
            accumulatedSize = 0;
        }

               // Append message to buffer
        buffer.append(completeMessage);
        accumulatedSize += completeMessage.size();

        if (totalBytes > 0) {
            const int percent = static_cast<int>((processedBytes * 100) / totalBytes);
            progressDialog.setValue(qMin(percent, 100));
            QApplication::processEvents();
        }
    }

           // Write remaining buffer if not empty
    if (!buffer.isEmpty()) {
        QString outputFileName = QString("%1/%2_%3.%4")
        .arg(destinationFolder)
            .arg(baseName)
            .arg(fileIndex++)
            .arg(extension);

        QFile output(outputFileName);
        if (output.open(QIODevice::WriteOnly)) {
            output.write(buffer);
            output.close();
            qDebug() << "Written last split:" << QDir::toNativeSeparators(outputFileName);
        } else if (errorText.isEmpty()) {
            errorText = QString("Cannot create file %1.").arg(QDir::toNativeSeparators(outputFileName));
        }
    }

    progressDialog.setValue(100);
    progressDialog.close();

    if (!errorText.isEmpty()) {
        QMessageBox::warning(this, "DLT Viewer",
                             QString("Split incomplete: %1\n%2 of %3 bytes were processed.")
                                 .arg(errorText).arg(processedBytes).arg(totalBytes));
    } else if (fileIndex == 1) {
        QMessageBox::warning(this, "DLT Viewer", "Split produced no files: no DLT messages found.");
    }

    m_file->close();
}
