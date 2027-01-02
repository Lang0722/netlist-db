// Names with open letters (src/view/pattern.h).
#include <gtest/gtest.h>

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "view/pattern.h"

using spice::view::fits_pattern;
using spice::view::PatternFit;
using std::string;

namespace {

const std::vector<string> kPatterns = {"x1",   "X1.*",  "*",     "*.m1", "x?.x2", "x*2*", "**2",
                                       "?1.*", "x1.x2", "*.*.*", "*x2",  "x1?",   ""};
const std::vector<string> kNames = {"x1", "x2", "x12", "m1", "X1.x2", "x1.x22", "x3.x2.m1", ""};

using Key = std::vector<std::uint32_t>;

} // namespace

// A path grows on the way down: it fits as if it had been there from the start
TEST(ViewPattern, ANameThatGrows) {
    for (const string& pattern : kPatterns) {
        // What each of these texts behind the name makes of it, by the key of the name
        std::map<Key, std::vector<bool>> known;
        for (const string& name : kNames) {
            for (size_t k = 0; k <= name.size(); ++k) {
                PatternFit fit(pattern);
                fit.add(name.substr(0, k));
                fit.add(name.substr(k));
                EXPECT_EQ(fit.fits(), fits_pattern(name, pattern)) << name << " " << pattern;
            }
            PatternFit fit(pattern);
            fit.add(name);
            Key key;
            fit.add_key(key);
            std::vector<bool> behind;
            for (const string& more : kNames) {
                PatternFit whole = fit;
                whole.add(more);
                behind.push_back(whole.fits());
                EXPECT_EQ(whole.fits(), fits_pattern(name + more, pattern))
                    << name + more << " " << pattern;
                if (whole.fits()) {
                    EXPECT_TRUE(fit.can_fit()) << name << " " << pattern;
                }
            }
            EXPECT_EQ(known.try_emplace(key, behind).first->second, behind)
                << name << " " << pattern;
        }
    }
    PatternFit fit("x1.*");
    fit.add("x2");
    EXPECT_FALSE(fit.can_fit()); // (so nothing below it is looked at)
}
