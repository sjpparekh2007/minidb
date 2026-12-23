#ifndef MINIDB_SQL_PARSER_HPP
#define MINIDB_SQL_PARSER_HPP

#include "types.hpp"
#include <string>
#include <vector>

namespace minidb {

enum class TokenType {
    IDENT,
    INT_LIT,
    DOUBLE_LIT,
    STRING_LIT,
    STAR,
    COMMA,
    SEMICOLON,
    LPAREN,
    RPAREN,
    EQ,
    NEQ,
    LT,
    LTE,
    GT,
    GTE,
    END_OF_INPUT,
    INVALID
};

struct Token {
    TokenType type;
    std::string text;
    size_t pos;
    Token(TokenType t = TokenType::INVALID, const std::string& s = "", size_t p = 0)
        : type(t), text(s), pos(p) {}
};

enum class StmtType {
    INVALID,
    CREATE_TABLE,
    CREATE_INDEX,
    DROP_TABLE,
    INSERT,
    SELECT,
    UPDATE,
    DELETE_STMT,
    SHOW_TABLES,
    SHOW_INDEXES,
    DESCRIBE,
    EXPLAIN
};

enum class CondOp {
    EQ,
    NEQ,
    LT,
    LTE,
    GT,
    GTE,
    BETWEEN,
    LIKE
};

struct Condition {
    std::string column;
    CondOp op;
    Value value;
    Value value2; // Used for BETWEEN
    std::string connector; // "" or "AND" or "OR" joining with previous condition

    Condition() : op(CondOp::EQ) {}
};

struct SelectItem {
    bool is_star;
    std::string agg_func; // "", "COUNT", "SUM", "AVG", "MIN", "MAX"
    std::string column;   // "*" for COUNT(*) or column name
    std::string alias;

    SelectItem() : is_star(false) {}
};

struct Assignment {
    std::string column;
    Value value;
};

struct ParsedStatement {
    StmtType type;
    std::string table_name;
    std::string index_name;
    std::string index_column;

    // CREATE TABLE
    std::vector<ColumnDef> columns;

    // INSERT
    std::vector<std::string> insert_columns;
    std::vector<std::vector<Value> > insert_rows;

    // SELECT
    std::vector<SelectItem> select_items;
    bool has_order_by;
    std::string order_by_col;
    bool order_desc;
    bool has_limit;
    size_t limit_value;

    // UPDATE
    std::vector<Assignment> assignments;

    // WHERE
    std::vector<Condition> where_conditions;

    // EXPLAIN target
    bool is_explain;

    ParsedStatement()
        : type(StmtType::INVALID), has_order_by(false), order_desc(false),
          has_limit(false), limit_value(0), is_explain(false) {}
};

class SqlParser {
public:
    static bool parse(const std::string& sql, ParsedStatement& out_stmt, std::string& err);
    static std::string cond_op_to_string(CondOp op);

private:
    std::vector<Token> tokens_;
    size_t pos_;

    explicit SqlParser(const std::vector<Token>& toks) : tokens_(toks), pos_(0) {}

    static bool tokenize(const std::string& sql, std::vector<Token>& out_tokens, std::string& err);

    const Token& peek() const;
    const Token& advance();
    bool match(TokenType t);
    bool match_keyword(const std::string& kw);
    bool expect_keyword(const std::string& kw, std::string& err);
    bool expect_ident(std::string& out, std::string& err);

    bool parse_statement(ParsedStatement& stmt, std::string& err);
    bool parse_create(ParsedStatement& stmt, std::string& err);
    bool parse_drop(ParsedStatement& stmt, std::string& err);
    bool parse_insert(ParsedStatement& stmt, std::string& err);
    bool parse_select(ParsedStatement& stmt, std::string& err);
    bool parse_update(ParsedStatement& stmt, std::string& err);
    bool parse_delete(ParsedStatement& stmt, std::string& err);
    bool parse_show(ParsedStatement& stmt, std::string& err);
    bool parse_describe(ParsedStatement& stmt, std::string& err);
    bool parse_where(std::vector<Condition>& out_conds, std::string& err);
    bool parse_literal(Value& out_val, std::string& err);
};

} // namespace minidb

#endif // MINIDB_SQL_PARSER_HPP
