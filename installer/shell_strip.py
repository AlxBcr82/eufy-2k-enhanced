"""Remove comment-only lines and indentation from shell scripts packed into the image.

The image has almost no free space. Comments and indentation are the parts of
a script that can go without changing what it does. A line is removed only
when it starts with '#', and indentation only when the line starts, outside
any quoted string, command substitution, here-document or backslash
continuation; anything the scanner is unsure about is kept.
"""
import re
import shutil
import subprocess

HEREDOC=re.compile(r"<<(-?)\s*\\?(?:(['\"])(.+?)\2|([^\s;|&<>()'\"]+))")
# Aliases can hide a here-document; LINENO changes when comment lines go.
ALIAS=re.compile(r"^(?![ \t]*#).*\balias\b",re.M)


def strip_comments(text):
    if ALIAS.search(text) or 'LINENO' in text:raise ValueError('Script uses alias or LINENO; refusing to strip it.')
    out=[];stack=[];heredoc=None;continued=False
    for number,line in enumerate(text.split('\n')):
        if heredoc is not None:
            out.append(line)
            word,dash=heredoc
            if (line.lstrip('\t') if dash else line)==word:heredoc=None
            continue
        if not stack and not continued:
            body=line.strip()
            if body.startswith('#') and not (number==0 and body.startswith('#!')):continue
            line=line.lstrip(' \t')
        out.append(line)
        i=0;pending=None;joined=continued;continued=False
        while i<len(line):
            c=line[i];top=stack[-1] if stack else None
            if top=="'":
                if c=="'":stack.pop()
            elif top=='"':
                if c=='\\':i+=1
                elif c=='"':stack.pop()
                elif line.startswith('$((',i):stack.append('((');i+=2
                elif line.startswith('$(',i):stack.append('$(');i+=1
                elif c=='`':raise ValueError('Backquote inside a string; refusing to strip this script.')
            else:
                if c=='\\':
                    continued=i==len(line)-1;i+=1
                elif c in '\'"':stack.append(c)
                elif c=='`':raise ValueError('Backquote command substitution; refusing to strip this script.')
                elif line.startswith('$((',i):stack.append('((');i+=2
                elif line.startswith('$(',i):stack.append('$(');i+=1
                elif top is None and line.startswith('((',i):stack.append('((');i+=1
                elif top=='((' and line.startswith('))',i):stack.pop();i+=1
                elif c=='(' and top is not None:stack.append('(')
                elif c==')' and top in ('$(','('):stack.pop()
                elif c=='#' and top!='((' and (i==0 or line[i-1] in ' \t;'):break
                elif line.startswith('<<<',i):i+=2
                elif c=='<' and top in (None,'$('):
                    match=HEREDOC.match(line,i)
                    if match:
                        end=match.end()
                        if (pending is not None or joined or line.endswith('\\') or
                                (end<len(line) and line[end] not in ' \t;|&)<>')):
                            raise ValueError('Here-document this scanner cannot follow; refusing to strip this script.')
                        pending=(match.group(3) or match.group(4),match.group(1)=='-');i=end-1
            i+=1
        # The body starts on the next line, also inside $(...); never inside a string.
        if pending is not None and (not stack or stack[-1]=='$('):heredoc=pending
    if stack or heredoc is not None:raise ValueError('Unbalanced quoting; refusing to strip this script.')
    return '\n'.join(out)


def parsed(text):
    """Bash's printout of the script as a function: formatting gone, strings and here-documents exact."""
    body=text.split('\n',1)[1] if text.startswith('#!') else text
    return subprocess.run(['bash','-c','__f() {\n'+body+'\n}\ndeclare -f __f'],check=True,capture_output=True,text=True).stdout


def strip_script(text):
    """The output never depends on the host; bash only checks it, and without that check the build fails."""
    stripped=strip_comments(text)
    if not shutil.which('bash'):raise ValueError('Bash is needed to check stripped scripts.')
    try:same=parsed(stripped)==parsed(text)
    except subprocess.CalledProcessError:
        raise ValueError('Bash cannot read this script, so stripping cannot be checked.') from None
    if not same:raise ValueError('Stripping would change what this script does.')
    return stripped
