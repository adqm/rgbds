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

struct Reference {
    std::string var;
    int value;
};

struct Label {
    std::string name;
    int section_id;
    int start;
};

struct Line {
    std::string text;
    std::vector<Span> spans;
    std::vector<int> expanded_lines; // which lines does this one actually run?
    std::vector<Reference> references;
    std::vector<Label> labels;
    bool is_expanded = false;
};

struct SourceFile {
    std::string name;
    int first_line; // index into `lines`
    int num_lines;
};

struct Block {
    bool is_expansion;
    int first_line;
    int parent_line; // INCLUDE line for files, invocation line for macros
};


static bool do_listing = false;
static std::string listing_path;
static FILE *listing_file;

static std::vector<SourceFile> files;
static std::vector<Block> blocks;

static std::vector<Line> lines;
static int current_line = 0;


static inline bool in_expansion() {
    return blocks.back().is_expansion;
}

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

    Block block;
    block.is_expansion = false;
    block.first_line = file.first_line;
    block.parent_line = current_line;
    blocks.push_back(block);
}

void listing_new_macro() {
    if (!do_listing) {
        return;
    }

    Block block;
    block.is_expansion = true;
    block.first_line = 0;
    block.parent_line = current_line;
    blocks.push_back(block);

    lines[current_line].is_expanded = true;
}

void listing_new_loop(int iteration) {
    if (!do_listing) {
        return;
    }

    Block block;
    block.is_expansion = true;
    block.first_line = 0;
    block.parent_line = current_line;

    if (iteration == 0) {
        lines[current_line].is_expanded = true;
    }

    // TODO: revisit this choice.
    // for loops directly in the file, the first iteration replaces the loop
    // definition (so isn't considered an expansion).  for loops already inside
    // an expanded thing, the whole thing is considered an expansion.
    if (!in_expansion()) {
        int endr_line = blocks.back().first_line + lexer_GetLineNo() - 1;
        if (iteration == 0) {
            lines[endr_line].is_expanded = true;
            block.is_expansion = false;
            // use the lines from the file as though we weren't in an expansion
            block.first_line = blocks.back().first_line;
        } else {
            // otherwise, stick this iteration right before the ENDR
            block.parent_line = endr_line - 1;
        }
    }

    blocks.push_back(block);
}

void listing_end_block() {
    if (!do_listing) {
        return;
    }

    current_line = blocks.back().parent_line;
    blocks.pop_back();
}

void listing_new_line() {
    if (!do_listing) {
        return;
    }

    if (in_expansion()) {
        Line line;
        lines.push_back(line);
        current_line = lines.size() - 1;
        lines[blocks.back().parent_line].expanded_lines.push_back(current_line);
    } else {
        current_line = blocks.back().first_line + lexer_GetLineNo() - 1;
    }
}

void listing_new_reference(std::string var, int val) {
    if (!do_listing) {
        return;
    }

    Reference ref;
    ref.var = var;
    ref.value = val;
    lines[current_line].references.push_back(ref);
}

void listing_new_label(std::string name) {
    if (!do_listing) {
        return;
    }

    Label label;
    label.name = name;
    label.section_id = sect_GetSymbolSection()->getID();
    label.start = sect_GetSymbolOffset();
    lines[current_line].labels.push_back(label);
}

void listing_add_char(int c) {
    if (do_listing && in_expansion()){
        if (c != EOF && c != '\n' && c != '\r') {
            lines[current_line].text += c;
        }
    }
}

void listing_add_text(std::string text) {
    for (unsigned int i=0; i < text.size(); i++) {
        listing_add_char(text[i]);
    }
}

int listing_current_line_length() {
    return do_listing ? lines[current_line].text.size() : 0;
}

void listing_truncate_current_line(int size) {
    if (do_listing && in_expansion()) {
        lines[current_line].text.resize(size);
    }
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

static bool listing_skip(Line &line) {
    if (line.spans.size() > 0 || line.labels.size() > 0) {
        return false;
    }
    for (unsigned int i=0; i < line.expanded_lines.size(); i++) {
        if (!listing_skip(lines[line.expanded_lines[i]])) {
            return false;
        }
    }
    return true;
}

static bool listing_pure_comment(Line &line) {
    size_t start = line.text.find_first_not_of(" \t");
    return start != std::string::npos && line.text[start] == ';';
}

static void listing_write_span(Span &span) {
    fprintf(listing_file, "span %d %d %d %d\n", span.section_id, span.start, span.size, span.is_data);
}

static void listing_write_label(Label &label) {
    fprintf(listing_file, "label %s %d %d\n", label.name.c_str(), label.section_id, label.start);
}

static void listing_write_line(Line &line, int depth) {
    fprintf(listing_file, "text %s\n", line.text.c_str());
    if (line.is_expanded) {
        fprintf(listing_file, "expand\n");
    }
    if (depth > 0) {
        fprintf(listing_file, "depth %d\n", depth);
    }
    for (unsigned int i=0; i < line.references.size(); i++) {
        fprintf(listing_file, "ref %s %d\n", line.references[i].var.c_str(), line.references[i].value);
    }

    for (unsigned int i=0; i < line.labels.size(); i++) {
        listing_write_label(line.labels[i]);
    }

    for (unsigned int i=0; i < line.spans.size(); i++) {
        listing_write_span(line.spans[i]);
    }

    for (unsigned int i=0; i < line.expanded_lines.size(); i++) {
        Line &exp = lines[line.expanded_lines[i]];
        if (listing_pure_comment(exp) || !listing_skip(exp)) {
            listing_write_line(exp, depth + 1);
        }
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
            listing_write_line(lines[files[i].first_line + j], 0);
        }
    }

    fclose(listing_file);
}
