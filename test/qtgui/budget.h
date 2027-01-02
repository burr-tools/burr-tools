#ifndef BURRTOOLS_QTGUI_TEST_BUDGET_H
#define BURRTOOLS_QTGUI_TEST_BUDGET_H

#include <QTest>

/* A time budget (AC-C08-08's 16 ms and the like): checked against the
 * code as built for use, only reported in a coverage or sanitizer build,
 * whose counters and checks make the hot loops several times slower than
 * any user sees them. */
#ifdef BURRTOOLS_INSTRUMENTED_BUILD
#define VERIFY_BUDGET(ms, budget)   qInfo("%.2f ms against a %.0f ms budget: not checked in an instrumented build", double(ms), double(budget))
#else
#define VERIFY_BUDGET(ms, budget)   QVERIFY2((ms) < (budget), qPrintable(QString::number(ms) + QStringLiteral(" ms")))
#endif

#endif
