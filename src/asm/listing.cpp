#include "asm/listing.hpp"

#include <fstream>
#include <stdio.h>
#include <string>
#include <vector>

#include "linkdefs.hpp"
#include "asm/fstack.hpp"
#include "asm/lexer.hpp"
#include "asm/section.hpp"

struct Span {
    int section_id;
    int start;
    int size;
    bool is_data = false;
};

struct Line {
    std::string text;
    std::vector<Span> spans;
};

struct SourceFile {
    std::string name;
    int first_line; // index into `lines`
    int num_lines;
};

static bool do_listing = false;
static std::string listing_path;
static FILE *listing_file;

static std::vector<SourceFile> files;
static std::vector<int> open_files;

static std::vector<Line> lines;
static int current_line = 0;


void listing_open(std::string path) {
    do_listing = true;
    listing_path = path;
}

void listing_new_file(std::string name) {
    if (!do_listing) {
        return;
    }

    SourceFile file;
    file.name = name;
    file.first_line = lines.size();

    std::ifstream source(name);
    std::string text;
    while (std::getline(source, text)) {
        Line line;
        line.text = text;
        lines.push_back(line);
    }

    file.num_lines = lines.size() - file.first_line;
    files.push_back(file);
    open_files.push_back(files.size() - 1);
}

void listing_end_file() {
    if (!do_listing) {
        return;
    }

    open_files.pop_back();
}

void listing_new_line() {
    if (!do_listing) {
        return;
    }

    current_line = files[open_files.back()].first_line + lexer_GetLineNo() - 1;
}

void listing_new_byte(Section &section, int offset) {
    if (!do_listing) {
        return;
    }

    int section_id = section.getID();
    std::vector<Span> &spans = lines[current_line].spans;

    // if this span comes right after the last one, expand that one instead
    if (spans.size() > 0) {
        Span &last = spans.back();
        if (last.section_id == section_id && last.start + last.size == offset) {
            last.size++;
            return;
        }
    }

    // otherwise, this is a new span
    Span span;
    span.section_id = section_id;
    span.start = offset;
    span.size = 1;
    spans.push_back(span);
}

void listing_mark_data() {
    if (!do_listing) {
        return;
    }

    // fix for pokered crash
    if (lines[current_line].spans.size() == 0) {
        return;
    }

    lines[current_line].spans.back().is_data = true;
}

static void listing_write_span(Span &span) {
    fprintf(listing_file, "span %d %d %d %d\n", span.section_id, span.start, span.size, span.is_data);
}

static void listing_write_line(Line &line) {
    fprintf(listing_file, "text %s\n", line.text.c_str());
    for (unsigned int i=0; i < line.spans.size(); i++) {
        listing_write_span(line.spans[i]);
    }
}

void listing_write() {
    if (!do_listing) {
        return;
    }

    listing_file = fopen(listing_path.c_str(), "wb");
    fprintf(listing_file, "rgblst %s\n", RGBDS_LISTING_REV);

    for (unsigned int i=0; i < files.size(); i++) {
        fprintf(listing_file, "file %s\n", files[i].name.c_str());
        for (int j=0; j < files[i].num_lines; j++) {
            listing_write_line(lines[files[i].first_line + j]);
        }
    }

    fclose(listing_file);
}
