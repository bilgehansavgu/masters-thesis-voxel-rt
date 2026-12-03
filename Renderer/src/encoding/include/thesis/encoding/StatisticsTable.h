#pragma once

// Side: CPU

#include <nlohmann/json.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace thesis::encoding {

// Numbers of an encoding (EncodedModel::statistics or IEncoding::analyze) as a table for people.
// The window shows these tables without knowing any encoding.
struct StatisticsTable {
    struct Row {
        std::string key;   // as in the JSON, e.g. "4_to_7"
        std::string label; // for people, e.g. "4-7"
        double value = 0.0;
        bool total = false; // the "total" entry of its table
    };

    std::string key;   // as in the JSON, e.g. "pointer_runs_by_length"; empty for the top level
    std::string title; // for people, e.g. "Pointer runs by length"; empty for the top level
    std::vector<Row> rows;
    // The rows split one whole: the table has a "total" entry, or its name says "<what>_by_<how>".
    bool partsOfWhole = false;

    // The whole that the rows split: the "total" entry if there is one, else the sum of the rows.
    [[nodiscard]] double whole() const;
};

// The tables of `statistics`: first the plain numbers of the top level (one table without a
// title, left out if there are none), then each object whose entries are all numbers, the tables
// with a "total" entry first, the rest in JSON order. Strings, booleans, arrays and deeper objects
// are left out. Null gives no table. Throws std::invalid_argument if `statistics` is neither null
// nor an object.
[[nodiscard]] std::vector<StatisticsTable> statisticsTables(const nlohmann::json& statistics);

// A JSON key for people: "pointer_runs_by_length" -> "Pointer runs by length", "4_to_7" -> "4-7",
// "4_or_more" -> "4+".
[[nodiscard]] std::string statisticsLabel(std::string_view key);

} // namespace thesis::encoding
