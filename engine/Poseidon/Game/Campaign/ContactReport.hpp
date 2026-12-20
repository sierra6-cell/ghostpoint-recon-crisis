#pragma once

// A contact report from one team to another on the radio:
// "Alpha, this is Bravo, contact, enemy, four men, BMP, 032047":
// receiving team, sending team, "contact", "enemy" or "unknown", what is
// there (all of it in the one 100 m grid square), and the 6-figure grid.
// Spoken with the stock voice's words (CfgVoice Words ids) and written as
// the line in the chat.

#include <cctype>
#include <string>
#include <vector>

namespace Poseidon::ContactReport
{
// One kind of thing in the square: men on foot, or a vehicle type.
struct Item
{
    std::string word;    // its spoken word ("man", "BMP"); "" says only the number
    std::string written; // its written name, one ("BMP"; men: "man")
    std::string plural;  // ... more than one ("men"; "" = written + "s")
    int count = 1;
};

struct Line
{
    std::vector<std::string> words; // spoken, in turn
    std::string text;               // written
};

// The spoken word for a callsign: "Bravo" -> "bravo"
inline std::string CallsignWord(const std::string& callsign)
{
    std::string w;
    for (char c : callsign)
    {
        w += char(std::tolower((unsigned char)c));
    }
    return w;
}

inline const char* DigitWord(char d)
{
    static const char* const Digits[] = {"zero", "one", "two", "three", "four",
                                         "five", "six", "seven", "eight", "nine"};
    return d >= '0' && d <= '9' ? Digits[d - '0'] : "";
}

// A count of up to twelve as the voice says it ("four"); more: digit by digit
inline void SayCount(int n, std::vector<std::string>& words)
{
    static const char* const Small[] = {"zero", "one", "two",   "three", "four",   "five", "six",
                                        "seven", "eight", "nine", "ten", "eleven", "twelve"};
    if (n >= 0 && n <= 12)
    {
        words.push_back(Small[n]);
        return;
    }
    for (char d : std::to_string(n))
    {
        words.push_back(DigitWord(d));
    }
}

// thisIs: "Alpha, this is Bravo" (else "Alpha, Bravo"); enemy: identified as
// the enemy (else "unknown"); grid: the 6 figures.
inline Line Compose(const std::string& to, const std::string& from, bool thisIs, bool enemy,
                    const std::vector<Item>& items, const std::string& grid)
{
    Line line;
    line.words.push_back(CallsignWord(to));
    if (thisIs)
    {
        line.words.push_back("thisIs");
    }
    line.words.push_back(CallsignWord(from));
    line.words.push_back("contact");
    line.words.push_back(enemy ? "enemy" : "unknown");
    line.text = to + (thisIs ? ", this is " : ", ") + from + ", contact, " + (enemy ? "enemy" : "unknown");
    for (const Item& item : items)
    {
        if (item.count < 1)
        {
            continue;
        }
        if (item.count > 1)
        {
            SayCount(item.count, line.words);
        }
        if (!item.word.empty())
        {
            line.words.push_back(item.word);
        }
        line.text += ", ";
        if (item.count > 1)
        {
            line.text += std::to_string(item.count) + " " +
                         (item.plural.empty() ? item.written + "s" : item.plural);
        }
        else
        {
            line.text += item.written;
        }
    }
    for (char d : grid)
    {
        line.words.push_back(DigitWord(d));
    }
    line.text += ", " + grid;
    return line;
}

// The words as one space-separated string (as the radio message keeps them)
inline std::string Joined(const std::vector<std::string>& words)
{
    std::string s;
    for (const std::string& w : words)
    {
        if (w.empty())
        {
            continue;
        }
        s += s.empty() ? "" : " ";
        s += w;
    }
    return s;
}
} // namespace Poseidon::ContactReport
