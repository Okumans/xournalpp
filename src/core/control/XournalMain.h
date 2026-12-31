/*
 * Xournal++
 *
 * Xournal main entry, commandline parser
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once




namespace XournalMain {
auto run(int argc, char** argv) -> int;
void initLocalisation();
/// Before the program ends: nothing may use a PDF while static objects are destroyed. See LeavableThread::joinLeft()
void waitForThreads();
}
