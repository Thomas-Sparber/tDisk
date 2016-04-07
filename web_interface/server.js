var express = require('express');
var log = require("loglevel");

log.setLevel("debug");
var td = require("./td-objects.js");

var app = express();

/*var u = new td.User("tom");

u.setUsergroups( [] );

var wait = td.waitFor(u, function(){
	u.addUsergroup( "Admins" );
});

wait = td.waitFor([ wait,u ], function(){
	u.addUsergroup( "Powerusers" );
});

wait = td.waitFor([ wait,u ], function(){
	u.addUsergroup( "Users" );
});

var loadedGroups;
wait = td.waitFor([ wait,u ], function(){
	u.getUsergroups(function(groups){
		loadedGroups = groups;
	});
});

wait = td.waitFor([ wait,u ], function(){
	console.log(loadedGroups);
});*/



/*var ug = new td.User_Usergroup({ user: "tom", usergroup: "Admins" });
ug.load(function(){
	console.log(ug);
});*/

app.use(express.static(__dirname + '/webinterface'));

app.get("/request/control/:command*", function(req, res, next){
	var command = req.params.command;
	var request = req.params[0];
	if(request != null && request != "" && request[0] == "/")request = request.substring(1);
	var args = request.split("/");
	log.debug("Control request: " + command + " (" + request + "), " + args.length);

	td.callControlBackend(command, args, function(result){
		res.json(result);
	});
});



app.get("/request/tdisk/:tdisk/:command*", function(req, res, next){
	var tdisk = req.params.tdisk;
	var command = req.params.command;
	var request = req.params[0];
	if(request != null && request != "" && request[0] == "/")request = request.substring(1);
	var args = request.split("/");
	log.debug("tDisk " + tdisk + " request: " + command + " (" + request + "), " + args.length);

	td.callTDiskBackend(command, tdisk, args, function(result){
		res.send(result);
	});
});

//For the angular router
app.all('/*', function(req, res, next) {
    res.sendFile(__dirname + '/webinterface/index.html');
});

app.listen(8080);
