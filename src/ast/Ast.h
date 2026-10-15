#ifndef APEX3_AST_AST_H
#define APEX3_AST_AST_H

#include <memory>
#include <ostream>
#include <string>
#include <vector>

#include "common/Source.h"

namespace apex3 {

struct Expr;
struct Stmt;

typedef std::unique_ptr<Expr> ExprPtr;
typedef std::unique_ptr<Stmt> StmtPtr;

// Base class for all expressions. `print` renders a compact S-expression used
// by the `apex3 parse` command and by the unit tests.
struct Expr {
    Span span;
    virtual ~Expr() {}
    virtual void print(std::ostream& out) const = 0;
};

// Base class for all statements.
struct Stmt {
    Span span;
    virtual ~Stmt() {}
    virtual void print(std::ostream& out) const = 0;
};

// ---------------------------------------------------------------- expressions

struct LiteralExpr : Expr {
    enum class Kind { Nil, Bool, Int, Float, String };
    Kind kind = Kind::Nil;
    bool boolValue = false;
    long long intValue = 0;
    double floatValue = 0.0;
    std::string stringValue;

    void print(std::ostream& out) const override {
        switch (kind) {
        case Kind::Nil: out << "nil"; break;
        case Kind::Bool: out << (boolValue ? "true" : "false"); break;
        case Kind::Int: out << intValue; break;
        case Kind::Float: out << floatValue; break;
        case Kind::String: out << '"' << stringValue << '"'; break;
        }
    }
};

struct VariableExpr : Expr {
    std::string name;
    void print(std::ostream& out) const override { out << name; }
};

struct ThisExpr : Expr {
    void print(std::ostream& out) const override { out << "this"; }
};

struct AssignExpr : Expr {
    ExprPtr target;
    ExprPtr value;
    void print(std::ostream& out) const override {
        out << "(= ";
        target->print(out);
        out << ' ';
        value->print(out);
        out << ')';
    }
};

struct BinaryExpr : Expr {
    ExprPtr left;
    std::string op;
    ExprPtr right;
    void print(std::ostream& out) const override {
        out << '(' << op << ' ';
        left->print(out);
        out << ' ';
        right->print(out);
        out << ')';
    }
};

struct UnaryExpr : Expr {
    std::string op;
    ExprPtr operand;
    void print(std::ostream& out) const override {
        out << '(' << op << ' ';
        operand->print(out);
        out << ')';
    }
};

struct CallExpr : Expr {
    ExprPtr callee;
    std::vector<ExprPtr> arguments;
    void print(std::ostream& out) const override {
        out << "(call ";
        callee->print(out);
        for (std::size_t i = 0; i < arguments.size(); ++i) {
            out << ' ';
            arguments[i]->print(out);
        }
        out << ')';
    }
};

struct GetExpr : Expr {
    ExprPtr object;
    std::string name;
    void print(std::ostream& out) const override {
        out << "(get ";
        object->print(out);
        out << ' ' << name << ')';
    }
};

struct IndexExpr : Expr {
    ExprPtr object;
    ExprPtr index;
    void print(std::ostream& out) const override {
        out << "(index ";
        object->print(out);
        out << ' ';
        index->print(out);
        out << ')';
    }
};

struct ArrayExpr : Expr {
    std::vector<ExprPtr> elements;
    void print(std::ostream& out) const override {
        out << "(array";
        for (std::size_t i = 0; i < elements.size(); ++i) {
            out << ' ';
            elements[i]->print(out);
        }
        out << ')';
    }
};

struct NewExpr : Expr {
    std::string className;
    std::vector<ExprPtr> arguments;
    void print(std::ostream& out) const override {
        out << "(new " << className;
        for (std::size_t i = 0; i < arguments.size(); ++i) {
            out << ' ';
            arguments[i]->print(out);
        }
        out << ')';
    }
};

// ----------------------------------------------------------------- statements

struct ExprStmt : Stmt {
    ExprPtr expr;
    void print(std::ostream& out) const override { expr->print(out); }
};

struct LetStmt : Stmt {
    std::string name;
    ExprPtr initializer; // may be null
    void print(std::ostream& out) const override {
        out << "(let " << name;
        if (initializer) {
            out << ' ';
            initializer->print(out);
        }
        out << ')';
    }
};

struct MethodDecl {
    std::string name;
    std::vector<std::string> params;
    std::vector<StmtPtr> body;
    Span span;

    void print(std::ostream& out) const {
        out << "(method " << name << " (";
        for (std::size_t i = 0; i < params.size(); ++i) {
            if (i) out << ' ';
            out << params[i];
        }
        out << ')';
        for (std::size_t i = 0; i < body.size(); ++i) {
            out << ' ';
            body[i]->print(out);
        }
        out << ')';
    }
};

struct FunctionStmt : Stmt {
    std::string name;
    std::vector<std::string> params;
    std::vector<StmtPtr> body;
    void print(std::ostream& out) const override {
        out << "(fn " << name << " (";
        for (std::size_t i = 0; i < params.size(); ++i) {
            if (i) out << ' ';
            out << params[i];
        }
        out << ')';
        for (std::size_t i = 0; i < body.size(); ++i) {
            out << ' ';
            body[i]->print(out);
        }
        out << ')';
    }
};

struct ClassStmt : Stmt {
    std::string name;
    std::string baseName; // empty when none
    std::vector<MethodDecl> methods;
    void print(std::ostream& out) const override {
        out << "(class " << name;
        if (!baseName.empty()) out << " extends " << baseName;
        for (std::size_t i = 0; i < methods.size(); ++i) {
            out << ' ';
            methods[i].print(out);
        }
        out << ')';
    }
};

struct IfStmt : Stmt {
    ExprPtr condition;
    StmtPtr thenBranch;
    StmtPtr elseBranch; // may be null
    void print(std::ostream& out) const override {
        out << "(if ";
        condition->print(out);
        out << ' ';
        thenBranch->print(out);
        if (elseBranch) {
            out << ' ';
            elseBranch->print(out);
        }
        out << ')';
    }
};

struct WhileStmt : Stmt {
    ExprPtr condition;
    StmtPtr body;
    void print(std::ostream& out) const override {
        out << "(while ";
        condition->print(out);
        out << ' ';
        body->print(out);
        out << ')';
    }
};

struct ForStmt : Stmt {
    StmtPtr initializer; // may be null
    ExprPtr condition;   // may be null
    ExprPtr increment;   // may be null
    StmtPtr body;
    void print(std::ostream& out) const override {
        out << "(for ";
        if (initializer) initializer->print(out); else out << '-';
        out << ' ';
        if (condition) condition->print(out); else out << '-';
        out << ' ';
        if (increment) increment->print(out); else out << '-';
        out << ' ';
        body->print(out);
        out << ')';
    }
};

struct ReturnStmt : Stmt {
    ExprPtr value; // may be null
    void print(std::ostream& out) const override {
        out << "(return";
        if (value) {
            out << ' ';
            value->print(out);
        }
        out << ')';
    }
};

struct ThrowStmt : Stmt {
    ExprPtr value;
    void print(std::ostream& out) const override {
        out << "(throw ";
        value->print(out);
        out << ')';
    }
};

struct TryStmt : Stmt {
    StmtPtr tryBlock;
    std::string catchVar;
    StmtPtr catchBlock;
    void print(std::ostream& out) const override {
        out << "(try ";
        tryBlock->print(out);
        out << " (catch " << catchVar << ' ';
        catchBlock->print(out);
        out << "))";
    }
};

struct BlockStmt : Stmt {
    std::vector<StmtPtr> statements;
    void print(std::ostream& out) const override {
        out << "(block";
        for (std::size_t i = 0; i < statements.size(); ++i) {
            out << ' ';
            statements[i]->print(out);
        }
        out << ')';
    }
};

// Literal HTML placeholder produced from a `<apex3= expr >` echo tag.
struct EchoStmt : Stmt {
    ExprPtr expr;
    void print(std::ostream& out) const override {
        out << "(echo ";
        expr->print(out);
        out << ')';
    }
};

// Loads and runs another Apex3 source file (module / part) in the shared
// global scope. The path is a string literal: a relative path (parts/
// nav.apx3) or a scoped package name ("@Apex3/demo").
struct ImportStmt : Stmt {
    std::string path;
    void print(std::ostream& out) const override {
        out << "(import \"" << path << "\")";
    }
};

} // namespace apex3

#endif // APEX3_AST_AST_H
