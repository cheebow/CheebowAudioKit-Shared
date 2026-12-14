// SPDX-License-Identifier: AGPL-3.0-or-later
// JUCE UnitTest のランナー。引数 1 つで、そのカテゴリだけを実行する ("name:<文字列>" なら、名前で選ぶ)。
// 由来: POLYBRISK tests/TestMain.cpp の構成 (docs/REUSE_LOG.md)。
#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdio>

int main (int argc, char** argv)
{
    // APVTS が Timer / MessageManager を使うため GUI サブシステムを初期化する
    juce::ScopedJuceInitialiser_GUI juceInit;

    juce::UnitTestRunner runner;
    runner.setAssertOnFailure (false);

    if (argc > 1 && juce::String::fromUTF8 (argv[1]).startsWith ("name:"))
    {
        // name:<文字列> 名前にその文字列を含むテストだけ (例: "name:presets")
        const auto part = juce::String::fromUTF8 (argv[1]).fromFirstOccurrenceOf ("name:", false, false);
        juce::Array<juce::UnitTest*> selected;
        for (auto* t : juce::UnitTest::getAllTests())
            if (t->getName().containsIgnoreCase (part)) selected.add (t);
        runner.runTests (selected);
    }
    else if (argc > 1)
        runner.runTestsInCategory (juce::String::fromUTF8 (argv[1]));
    else
        runner.runAllTests();

    int failures = 0, passes = 0;

    for (int i = 0; i < runner.getNumResults(); ++i)
    {
        failures += runner.getResult (i)->failures;
        passes += runner.getResult (i)->passes;
    }

    std::printf ("\n%d passed, %d failed\n", passes, failures);

    if (passes + failures == 0)
    {
        std::printf ("no tests ran\n");
        return 2;
    }

    return failures == 0 ? 0 : 1;
}
