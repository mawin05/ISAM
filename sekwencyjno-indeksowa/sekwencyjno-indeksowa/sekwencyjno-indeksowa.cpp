#include <iostream>
#include <vector>
#include <fstream>
#include <random>
#include <set>
#include <limits>
#include <string>
#include <sstream>
#include <algorithm>

using namespace std;

const int b = 4;
const double alpha = 0.5;
const double autofactor = 1.5;

struct IndexEntry {
    int firstRecordKey;
    int pageId;
};

const int bi = b;

struct Record {
    int key;
    long long value;
    int nextRecordIndex = -1;
};

struct Page {
    int id;
    int recordCount = 0;
    Record records[b];
};

struct Index {
    vector<IndexEntry> index;
    const size_t pageSize = b * sizeof(IndexEntry);

    void loadIndex() {
        ifstream file("index.bin", ios::in | ios::binary);
        if (!file.is_open()) return;
        index.clear();
        vector<IndexEntry> buff(b);

        while (true) {
            file.read(reinterpret_cast<char*>(buff.data()), pageSize);

            streamsize bytesRead = file.gcount();

            if (bytesRead <= 0) break;

            int entriesRead = bytesRead / sizeof(IndexEntry);

            for (int i = 0; i < entriesRead; i++) {
                index.push_back(buff[i]);
            }
            if (file.eof()) break;
        }

        file.close();
    }

    Index() {
        loadIndex();
    }
};

enum class PageType {
    Primary,
    Overflow
};

enum class FileType {
    Primary,
    Overflow
};


class DiskManager {
private:
    fstream primaryFile;
    fstream overflowFile;
    int readCount = 0;
    int writeCount = 0;

public:
    DiskManager() {
        openFiles();
    }

    void openFiles() {
        if (!primaryFile.is_open()) {
            primaryFile.open("primary.bin", ios::in | ios::out | ios::binary);
            if (!primaryFile.good()) {
                primaryFile.open("primary.bin", ios::out | ios::binary | ios::trunc);
                primaryFile.close();
                primaryFile.open("primary.bin", ios::in | ios::out | ios::binary);
            }
        }
        if (!overflowFile.is_open()) {
            overflowFile.open("overflow.bin", ios::in | ios::out | ios::binary);
            if (!overflowFile.good()) {
                overflowFile.open("overflow.bin", ios::out | ios::binary | ios::trunc);
                overflowFile.close();
                overflowFile.open("overflow.bin", ios::in | ios::out | ios::binary);
            }
        }
    }

    void closeFiles() {
        if (primaryFile.is_open()) primaryFile.close();
        if (overflowFile.is_open()) overflowFile.close();
    }

    void readPage(int pageId, Page& page, PageType type) {
        fstream* fileStream = (type == PageType::Primary) ? &primaryFile : &overflowFile;
        fileStream->clear();

        long offset = pageId * sizeof(Page);
        fileStream->seekg(offset, ios::beg);
        fileStream->read(reinterpret_cast<char*>(&page), sizeof(Page));

        if (fileStream->gcount() != sizeof(Page)) {
            page.id = pageId;
            page.recordCount = 0;
            for (int i = 0; i < b; i++) page.records[i].nextRecordIndex = -1;
        }

        this->readCount++;
    }

    void writePage(Page& page, PageType type) {
        fstream* fileStream = (type == PageType::Primary) ? &primaryFile : &overflowFile;
        fileStream->clear();

        long offset = page.id * sizeof(Page);
        fileStream->seekp(offset, ios::beg);
        fileStream->write(reinterpret_cast<char*>(&page), sizeof(Page));

        fileStream->flush();
        this->writeCount++;
    }

    long getFileSize(FileType type) {
        fstream* fileStream = (type == FileType::Primary) ? &primaryFile : &overflowFile;
        fileStream->clear();
        fileStream->seekp(0, ios::end);
        return fileStream->tellp();
    }

    void clearFiles() {
        closeFiles();
        primaryFile.open("primary.bin", ios::out | ios::binary | ios::trunc);
        primaryFile.close();
        overflowFile.open("overflow.bin", ios::out | ios::binary | ios::trunc);
        overflowFile.close();
        openFiles();

        readCount = 0;
        writeCount = 0;
    }

    void resetStats() {
        readCount = 0;
        writeCount = 0;
    }

    void getStats(int& reads, int& writes) {
        reads = this->readCount;
        writes = this->writeCount;
    }

    ~DiskManager() {
        closeFiles();
    }
};

Record getRecordFromOverflow(DiskManager& dm, int recordIndex) {
    int pageId = recordIndex / b;
    int offset = recordIndex % b;

    Page p;
    dm.readPage(pageId, p, PageType::Overflow);
    return p.records[offset];
}

int appendRecordToOverflow(DiskManager& dm, Record rec) {
    long size = dm.getFileSize(FileType::Overflow);

    int totalPages = (size + sizeof(Page) - 1) / sizeof(Page);

    if (size == 0) totalPages = 0;

    int targetPageId = 0;
    int targetIndexInPage = 0;
    Page p;

    if (totalPages == 0) {
        targetPageId = 0;
        targetIndexInPage = 0;
    }
    else {
        dm.readPage(totalPages - 1, p, PageType::Overflow);
        if (p.recordCount < b) {
            targetPageId = totalPages - 1;
            targetIndexInPage = p.recordCount;
        }
        else {
            targetPageId = totalPages;
            targetIndexInPage = 0;
        }
    }

    if (targetIndexInPage == 0) {
        p.id = targetPageId;
        p.recordCount = 0;
    }

    p.records[targetIndexInPage] = rec;
    p.recordCount++;

    dm.writePage(p, PageType::Overflow);
    return (targetPageId * b) + targetIndexInPage;
}


bool compareIndexEntry(int key, const IndexEntry& a) {
    return key < a.firstRecordKey;
}

int findPageId(Index& idx, int key) {
    if (idx.index.empty()) return -1;
    auto it = upper_bound(idx.index.begin(), idx.index.end(), key, compareIndexEntry);
    if (it == idx.index.begin()) return -1;
    it--;
    return it->pageId;
}

bool compareRecords(const Record& a, const Record& b) {
    return a.key < b.key;
}

bool findRecord(DiskManager& dm, Index& idx, Record& record, int key, string& type) {
    int pageId = findPageId(idx, key);
    if (pageId == -1) pageId = 0; 

    Page page;
    dm.readPage(pageId, page, PageType::Primary);

    for (int i = 0; i < page.recordCount; i++) {
        if (page.records[i].key == key) {
            record = page.records[i];
            type = "Primary";
            return true;
        }

        bool checkChain = false;

        if (i == page.recordCount - 1) {
            checkChain = true;
        }
        else if (page.records[i + 1].key > key){
            checkChain = true;
        }

        if (checkChain && page.records[i].nextRecordIndex != -1) {
            int currIdx = page.records[i].nextRecordIndex;
            while (currIdx != -1) {
                Record r = getRecordFromOverflow(dm, currIdx);
                if (r.key == key) {
                    record = r;
                    type = "Overflow";
                    return true;
                }
                currIdx = r.nextRecordIndex;
            }
        }
    }
    return false;
}

void reorganize(DiskManager& dm, Index& idx);

void addRecord(DiskManager& dm, Index& idx, int key, long long val) {
    int pageId = findPageId(idx, key);
    if (pageId == -1) pageId = 0;

    Page page;
    dm.readPage(pageId, page, PageType::Primary);

    Record newRecord;
    newRecord.key = key;
    newRecord.value = val;

    if (page.recordCount < b) {
        vector<Record> recs;
        for (int i = 0; i < page.recordCount; i++) recs.push_back(page.records[i]);
        recs.push_back(newRecord);
        sort(recs.begin(), recs.end(), compareRecords);

        for (int i = 0; i < recs.size(); i++) page.records[i] = recs[i];
        page.recordCount++;
        bool indexUpdated = false;
        for (auto& entry : idx.index) {
            if (entry.pageId == pageId) {
                entry.firstRecordKey = page.records[0].key;
                indexUpdated = true;
                break;
            }
        }
        if (!indexUpdated && page.recordCount > 0) {
            idx.index.push_back({ page.records[0].key, pageId });
            sort(idx.index.begin(), idx.index.end(), [](const IndexEntry& a, const IndexEntry& b) {
                return a.firstRecordKey < b.firstRecordKey;
                });
        }
        dm.writePage(page, PageType::Primary);

        long overflowSize = dm.getFileSize(FileType::Overflow);
        long primarySize = dm.getFileSize(FileType::Primary);
        if (primarySize > 0 && overflowSize >= (primarySize * autofactor)) {
            reorganize(dm, idx);
        }

        return;
    }

    if (key < page.records[0].key) {
        Record oldFirst = page.records[0];
        page.records[0] = newRecord;

        int newAddr = appendRecordToOverflow(dm, oldFirst);
        page.records[0].nextRecordIndex = newAddr;
        bool indexUpdated = false;

        for (auto& entry : idx.index) {
            if (entry.pageId == pageId) {
                entry.firstRecordKey = page.records[0].key;
                indexUpdated = true;
                break;
            }
        }

        if (!indexUpdated && page.recordCount > 0) {
            idx.index.push_back({ page.records[0].key, pageId });
            sort(idx.index.begin(), idx.index.end(), [](const IndexEntry& a, const IndexEntry& b) {
                return a.firstRecordKey < b.firstRecordKey;
                });
        }

        dm.writePage(page, PageType::Primary);
        long overflowSize = dm.getFileSize(FileType::Overflow);
        long primarySize = dm.getFileSize(FileType::Primary);
        if (primarySize > 0 && overflowSize >= (primarySize * autofactor)) {
            reorganize(dm, idx);
        }
        return;
    }

    int predIdxInPage = -1;

    for (int i = 0; i < page.recordCount; i++) {
        if (page.records[i].key < key) {
            predIdxInPage = i;
        }
        else {
            break;
        }
    }

    int currentAddr = page.records[predIdxInPage].nextRecordIndex;
    int prevAddr = -2;

    while (currentAddr != -1) {
        Record currRec = getRecordFromOverflow(dm, currentAddr);

        if (currRec.key > key) {
            break;
        }
        prevAddr = currentAddr;
        currentAddr = currRec.nextRecordIndex;
    }

    newRecord.nextRecordIndex = currentAddr;
    int newRecordAddr = appendRecordToOverflow(dm, newRecord);

    if (prevAddr == -2) {
        page.records[predIdxInPage].nextRecordIndex = newRecordAddr;
        bool indexUpdated = false;

        for (auto& entry : idx.index) {
            if (entry.pageId == pageId) {
                entry.firstRecordKey = page.records[0].key;
                indexUpdated = true;
                break;
            }
        }
        if (!indexUpdated && page.recordCount > 0) {
            idx.index.push_back({ page.records[0].key, pageId });
            sort(idx.index.begin(), idx.index.end(), [](const IndexEntry& a, const IndexEntry& b) {
                return a.firstRecordKey < b.firstRecordKey;
                });
        }
        dm.writePage(page, PageType::Primary);
    }
    else {
        Record prevRec = getRecordFromOverflow(dm, prevAddr);
        prevRec.nextRecordIndex = newRecordAddr;

        int pId = prevAddr / b;
        int pOffset = prevAddr % b;
        Page pOv;
        dm.readPage(pId, pOv, PageType::Overflow);
        pOv.records[pOffset] = prevRec;
        dm.writePage(pOv, PageType::Overflow);
    }

    long overflowSize = dm.getFileSize(FileType::Overflow);
    long primarySize = dm.getFileSize(FileType::Primary);
    if (primarySize > 0 && overflowSize >= (primarySize * autofactor)) {
        reorganize(dm, idx);
    }
}

void showTestFile() {
    ifstream file("test.txt");
    if (!file.is_open()) return;
    string line;
    cout << "=== TEST FILE CONTENT ===" << endl;
    while (getline(file, line)) cout << line << endl;
    cout << "=========================" << endl;
    file.close();
}

void generateTestFile(int N) {
    ofstream file("test.txt");
    random_device rd;
    mt19937 gen(rd());
    uniform_int_distribution<> keyDist(1, numeric_limits<int>::max());
    uniform_int_distribution<long long> valDist(1, 1787000000);
    set<int> keys;
    int generated = 0;
    while (generated < N) {
        int key = keyDist(gen);
        if (keys.find(key) != keys.end()) continue;
        long long val = valDist(gen);
        file << "add " << key << " " << val << endl;
        generated++;
        keys.insert(key);
    }
    file.close();
}

bool setRecordFromLine(Record& record, string s) {
    stringstream ss(s);
    string command;
    if (ss >> command >> record.key >> record.value) {
        record.nextRecordIndex = -1;
        return true;
    }
    return false;
}

void buildDatabase(DiskManager& dm, Index& index) {
    dm.clearFiles();
    ifstream file("test.txt");
    if (!file.is_open()) return;

    string line;
    vector<Record> records;
    while (getline(file, line)) {
        Record record;
        if (setRecordFromLine(record, line)) records.push_back(record);
    }
    file.close();

    sort(records.begin(), records.end(), compareRecords);

    int current = 0;
    Page currentPage;
    currentPage.id = current;
    index.index.clear();

    for (Record r : records) {
        if (currentPage.recordCount >= b) {
            dm.writePage(currentPage, PageType::Primary);
            index.index.push_back({ currentPage.records[0].key, current });
            current++;
            currentPage.id = current;
            currentPage.recordCount = 0;
        }
        currentPage.records[currentPage.recordCount] = r;
        currentPage.recordCount++;
    }
    if (currentPage.recordCount > 0) {
        dm.writePage(currentPage, PageType::Primary);
        index.index.push_back({ currentPage.records[0].key, current });
    }
    cout << "Built" << endl;
}

void printDataBaseContent(DiskManager& dm, int pageCount) {
    cout << "=== PRIMARY FILE ===" << endl;
    for (int i = 0; i < pageCount; i++) {
        Page p;
        dm.readPage(i, p, PageType::Primary);
        cout << "PAGE " << p.id << ":" << endl;
        for (int j = 0; j < b; j++) {
            if (j < p.recordCount) {
                cout << "  [" << p.records[j].key << "|" << p.records[j].value << "] -> " << p.records[j].nextRecordIndex << endl;
            }
            else {
                cout << "  ---" << endl;
            }
        }
    }
}

void printOverflowRaw(DiskManager& dm) {
    long size = dm.getFileSize(FileType::Overflow);
    int numPages = (size + sizeof(Page) - 1) / sizeof(Page);

    cout << "=== OVERFLOW FILE (RAW DUMP) ===" << endl;
    for (int i = 0; i < numPages; i++) {
        Page p;
        dm.readPage(i, p, PageType::Overflow);
        for (int j = 0; j < p.recordCount; j++) {
            int globalIdx = (i * b) + j;
            cout << "  IDX " << globalIdx << ": [" << p.records[j].key << "|" << p.records[j].value << "] -> " << p.records[j].nextRecordIndex << endl;
        }
    }
}

class Scanner {
    DiskManager& dm;
    int primaryPageCount;
    int currentPageId;
    Page currentPage;
    int recordId;
    int ofPointer;

public:
    Scanner(DiskManager& dm) : dm(dm) {
        primaryPageCount = (dm.getFileSize(FileType::Primary) + sizeof(Page) - 1) / sizeof(Page);
        currentPageId = 0;
        recordId = 0;
        ofPointer = -1;

        dm.readPage(0, currentPage, PageType::Primary);
    }

    bool recordsLeft() {
        if (currentPageId >= primaryPageCount) {
            return false;
        }
        if (currentPage.recordCount == 0) {
            return false;
        }
        return true;
    }

    Record getNext() {
        Record nextRecord;

        if (ofPointer == -1) {
            nextRecord = currentPage.records[recordId];
            ofPointer = nextRecord.nextRecordIndex;
            recordId++;
        }
        else {
            nextRecord = getRecordFromOverflow(dm, ofPointer);
            ofPointer = nextRecord.nextRecordIndex;
        }

        if (ofPointer == -1 && currentPage.recordCount == recordId) {
            currentPageId++;
            recordId = 0;
            if (currentPageId < primaryPageCount) {
                dm.readPage(currentPageId, currentPage, PageType::Primary);
            }
        }
        nextRecord.nextRecordIndex = -1;
        return nextRecord;
    }
};

void reorganize(DiskManager& dm, Index& idx) {
    Scanner scan(dm);

    int recordLimit = (int)floor(b * alpha);
    if (recordLimit < 1) recordLimit = 1;

    ofstream newPrimary("primary_temp.bin", ios::out | ios::binary);
    ofstream newOverflow("overflow_temp.bin", ios::out | ios::binary);
    newOverflow.close();
    ofstream newIndex("index_tmp.bin", ios::out | ios::binary);

    vector<IndexEntry> newIndexEntries;

    Page currentPage;
    currentPage.id = 0;
    currentPage.recordCount = 0;
    int pageCounter = 0;

    bool isFirstRecord = true;

    while (scan.recordsLeft()) {
        Record r = scan.getNext();

        if (isFirstRecord) {
            newIndexEntries.push_back({ r.key, 0 });
            isFirstRecord = false;
        }

        if (currentPage.recordCount >= recordLimit) {
            newPrimary.seekp(currentPage.id * sizeof(Page), ios::beg);
            newPrimary.write(reinterpret_cast<char*>(&currentPage), sizeof(Page));

            newIndexEntries.push_back({ r.key, pageCounter + 1 });

            pageCounter++;
            currentPage.id = pageCounter;
            currentPage.recordCount = 0;
        }
        currentPage.records[currentPage.recordCount] = r;
        currentPage.recordCount++;
    }

    if (currentPage.recordCount > 0) {
        newPrimary.seekp(currentPage.id * sizeof(Page), ios::beg);
        newPrimary.write(reinterpret_cast<char*>(&currentPage), sizeof(Page));
    }
    newPrimary.close();

    for (const auto& entry : newIndexEntries) {
        newIndex.write(reinterpret_cast<const char*>(&entry), sizeof(IndexEntry));
    }
    newIndex.close();

    dm.closeFiles();

    remove("primary.bin");
    remove("overflow.bin");
    remove("index.bin");

    if (rename("primary_temp.bin", "primary.bin") != 0) cout << "Error renaming primary!" << endl;
    if (rename("overflow_temp.bin", "overflow.bin") != 0) cout << "Error renaming overflow!" << endl;
    if (rename("index_tmp.bin", "index.bin") != 0) cout << "Error renaming index!" << endl;

    dm.openFiles();

    idx.loadIndex();
    cout << "Finished reorganization" << endl;
}

void scanFile(DiskManager& dm) {
    Scanner scan(dm);
    cout << "=== FILE CONTENT ===" << endl;
    while (scan.recordsLeft()) {
        Record r = scan.getNext();
        cout << "key: " << r.key << "     value: " << r.value << endl;
    }
    cout << "====================" << endl;
}

void deleteRecord(int key, DiskManager& dm, Index& idx) {
    Record r;
    string type;
    findRecord(dm, idx, r, key, type);

    if (type == "Primary" && r.nextRecordIndex == -1) {
        Page p;
        int pageId = findPageId(idx, key);
        dm.readPage(pageId, p, PageType::Primary);
        bool found = false;
        int deletedIndex = -1;
        for (int i = 0; i < p.recordCount; i++) {
            if (p.records[i].key == key) {
                found = true;
                deletedIndex = i;
            }
            if (found && deletedIndex!=p.recordCount-1) {
                p.records[i] = p.records[i + 1];
            }
        }
        p.recordCount--;
        dm.writePage(p, PageType::Primary);

        if (deletedIndex == 0 && p.recordCount > 0) {
            for (auto& entry : idx.index) {
                if (entry.pageId == pageId) {
                    entry.firstRecordKey = p.records[0].key;
                    break;
                }
            }
        }
        else if (p.recordCount == 0) {
            for (auto it = idx.index.begin(); it != idx.index.end(); ++it) {
                if (it->pageId == pageId) {
                    idx.index.erase(it);
                    break;
                }
            }
        }
    }
    else if (type == "Primary" && r.nextRecordIndex != -1) {
        Page p;
        int pageId = findPageId(idx, key);
        dm.readPage(pageId, p, PageType::Primary);
        for (int i = 0; i < p.recordCount; i++) {
            if (p.records[i].key == key) {
                int nextId = p.records[i].nextRecordIndex;
                Record next = getRecordFromOverflow(dm, nextId);
                p.records[i] = next;
                dm.writePage(p, PageType::Primary);

                if (i == 0) {
                    for (auto& entry : idx.index) {
                        if (entry.pageId == pageId) {
                            entry.firstRecordKey = next.key;
                            break;
                        }
                    }
                }

                break;
            }
        }
        dm.writePage(p, PageType::Primary);
    }
    else {
        int pageId = findPageId(idx, key);
        if (pageId == -1) pageId = 0;

        Page p;
        dm.readPage(pageId, p, PageType::Primary);

        for (int i = 0; i < p.recordCount; i++) {

            if (p.records[i].nextRecordIndex != -1) {

                int prevAddr = -1; 
                int currAddr = p.records[i].nextRecordIndex;

                while (currAddr != -1) {
                    Record currRec = getRecordFromOverflow(dm, currAddr);

                    if (currRec.key == key) {

                        int nextHop = currRec.nextRecordIndex; 

                        if (prevAddr == -1) {
                            p.records[i].nextRecordIndex = nextHop;
                            dm.writePage(p, PageType::Primary);
                        }
                        else {
                            int prevPageId = prevAddr / b;
                            int prevOffset = prevAddr % b;

                            Page prevPage;
                            dm.readPage(prevPageId, prevPage, PageType::Overflow);

                            prevPage.records[prevOffset].nextRecordIndex = nextHop;
                            dm.writePage(prevPage, PageType::Overflow);
                        }

                        return;
                    }
                    prevAddr = currAddr;
                    currAddr = currRec.nextRecordIndex;
                }
            }
        }
    }
}

void updateRecord(int key, long long value, DiskManager& dm, Index& idx) {
    Record r;
    string type;
    findRecord(dm, idx, r, key, type);

    int pageId = findPageId(idx, key);

    Page p;
    if (type == "Primary") {
        dm.readPage(pageId, p, PageType::Primary);
        for (int i = 0; i < p.recordCount; i++) {
            if (p.records[i].key == key) {
                p.records[i].value = value;
                break;
            }
        }
        dm.writePage(p, PageType::Primary);
    }
    else {
        dm.readPage(pageId, p, PageType::Primary);

        for (int i = 0; i < p.recordCount; i++) {

            if (p.records[i].nextRecordIndex != -1) {
                int currAddr = p.records[i].nextRecordIndex;

                while (currAddr != -1) {
                    int ovPageId = currAddr / b;  
                    int ovOffset = currAddr % b;

                    Page ovPage;
                    dm.readPage(ovPageId, ovPage, PageType::Overflow);

                    if (ovPage.records[ovOffset].key == key) {
                        ovPage.records[ovOffset].value = value;
                        dm.writePage(ovPage, PageType::Overflow);
                        return; 
                    }

                    currAddr = ovPage.records[ovOffset].nextRecordIndex;
                }
            }
        }
    }
}

void executeCommand(string command, istream& is, DiskManager& dm, Index& idx, bool showStats) {

    if (showStats) {
        dm.resetStats();
    }

    if (command == "gentest") {
        int n;
        is >> n;
        generateTestFile(n);
        showTestFile();
    }
    else if (command == "build") {
        buildDatabase(dm, idx);
    }
    else if (command == "show") {
        long size = dm.getFileSize(FileType::Primary);
        int physicalPageCount = (size + sizeof(Page) - 1) / sizeof(Page);

        printDataBaseContent(dm, physicalPageCount);
        printOverflowRaw(dm);
    }
    else if (command == "add") {
        int k;
        long long v;
        is >> k >> v;
        addRecord(dm, idx, k, v);
        cout << "Added." << endl;
    }
    else if (command == "find") {
        int k;
        is >> k;
        Record r;
        string t;
        if (findRecord(dm, idx, r, k, t)) {
            cout << "Found: " << r.key << "  value: " << r.value << " (" << t << ")" << endl;
        }
        else {
            cout << "Not found." << endl;
        }
    }
    else if (command == "reorg") {
        reorganize(dm, idx);
    }
    else if (command == "scan") {
        scanFile(dm);
    }
    else if (command == "del") {
        int key;
        is >> key;
        deleteRecord(key, dm, idx);
        cout << "Record deleted." << endl;
    }
    else if (command == "update") {
        int key;
        long long value;
        is >> key >> value;
        updateRecord(key, value, dm, idx);
        cout << "Record updated" << endl;
    }

    if (showStats) {
        int r, w;
        dm.getStats(r, w);
        cout << "STATS" << endl;
        cout << "Reads: " << r << ", Writes: " << w << endl;
    }
}

int main() {
    DiskManager dm;
    Index idx;
    bool showStats = false;

    dm.clearFiles();
    idx.index.clear();
    cout << "Database initialized (Empty)." << endl;

    while (true) {
        cout << "> ";
        string command;
        cin >> command;

        if (command == "exit") break;

        if (command == "file") {
            string filename;
            cin >> filename;
            ifstream file(filename);

            if (!file.is_open()) {
                cout << "Error: Could not open file " << filename << endl;
                continue;
            }

            string c;
            while (file >> c) {
                executeCommand(c, file, dm, idx, showStats);
            }
            file.close();
            cout << "Finished executing file commands" << endl;
            int r, w;
            dm.getStats(r, w);
            cout << "STATS:" << endl;
            cout << "Reads: " << r << endl;
            cout << "Writes: " << w << endl;
        }
        else if (command == "stats") {
            showStats = !showStats;
        }
        else {
            executeCommand(command, cin, dm, idx, showStats);
        }
    }
    return 0;
}