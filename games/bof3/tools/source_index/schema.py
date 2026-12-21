"""SQLite schema for the generated source-map index."""

SCHEMA = """
CREATE TABLE metadata(revision TEXT, parser TEXT);
CREATE TABLE images(image TEXT PRIMARY KEY, sha1 TEXT);
CREATE TABLE symbols(image TEXT, name TEXT, address INTEGER, type TEXT, size INTEGER,
                     PRIMARY KEY(image,name)) WITHOUT ROWID;
CREATE TABLE definitions(id INTEGER PRIMARY KEY, image TEXT, name TEXT, kind TEXT,
                         path TEXT, line INTEGER, address INTEGER, matched INTEGER);
CREATE TABLE edges(caller INTEGER, kind TEXT, name TEXT, target INTEGER, line INTEGER, slot INTEGER);
CREATE TABLE constants(owner INTEGER, slot INTEGER, value INTEGER, line INTEGER);
CREATE TABLE ids(name TEXT, value INTEGER, path TEXT, line INTEGER);
CREATE TABLE ports(image TEXT, name TEXT, implementation TEXT, test TEXT, scope TEXT);
CREATE VIEW links AS
 SELECT a.image, a.name AS caller, e.kind, e.slot, e.name AS target,
        b.image AS target_image, a.path, e.line, b.address AS target_address
 FROM edges e JOIN definitions a ON a.id=e.caller LEFT JOIN definitions b ON b.id=e.target;
"""
