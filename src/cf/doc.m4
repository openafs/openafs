AC_DEFUN([OPENAFS_DOC],[
AC_CHECK_PROGS([DOXYGEN], [doxygen])
AC_CHECK_PROGS([PERL], [perl])
AX_PROG_PERL_MODULES([
    Cwd
    File::Basename
    File::Copy
    File::Spec
    File::Spec::Functions
    Getopt::Long
    Pod::Man],
    [MAN_PAGES=yes], [MAN_PAGES=])

dnl These perl modules are only needed for generating the html versions of our
dnl manpages
AX_PROG_PERL_MODULES([
    Pod::Simple::HTMLBatch
    Pod::Simple::Search],
    [MAN_PAGES_HTML=yes], [MAN_PAGES_HTML=])

dnl These perl modules are only needed for checking pod syntax of the man
dnl pages sources. Pod::Checker 1.73 or later is required by check-pod.
AX_PROG_PERL_MODULES([
    Pod::Checker=1.73],
    [MAN_PAGES_CHECK=yes], [MAN_PAGES_CHECK=])

dnl Treat check-pod warnings as errors when checking is enabled.
AS_CASE([$enable_checking],
    [yes | all], [CHECK_POD_FLAGS=--warnings-as-errors])

dnl Optionally generate graphs with doxygen.
case "$with_dot" in
maybe)
    AC_CHECK_PROGS([DOT], [dot])
    AS_IF([test "x$DOT" = "x"], [HAVE_DOT="no"], [HAVE_DOT="yes"])
    ;;
yes)
    HAVE_DOT="yes"
    ;;
no)
    HAVE_DOT="no"
    ;;
*)
    HAVE_DOT="yes"
    DOT_PATH=$with_dot
esac

AC_SUBST(HAVE_DOT)
AC_SUBST(DOT_PATH)
AC_SUBST(PERL)
AC_SUBST([CHECK_POD_FLAGS])

AS_IF([test x$MAN_PAGES = xyes],
      [AC_SUBST([IF_MANPAGES], [])],
      [AC_SUBST([IF_MANPAGES], ['#'])])

AS_IF([test x$MAN_PAGES$MAN_PAGES_HTML = xyesyes],
      [AC_SUBST([IF_MANPAGES_HTML], [])],
      [AC_SUBST([IF_MANPAGES_HTML], ['#'])])

AS_IF([test x$MAN_PAGES_CHECK = xyes],
      [AC_SUBST([IF_MANPAGES_CHECK], [])],
      [AC_SUBST([IF_MANPAGES_CHECK], ['#'])])

])
