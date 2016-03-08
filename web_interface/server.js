var express = require('express');
var log = require("loglevel");
log.setLevel("debug");
var td = require("./td-objects.js");

var app = express();

/*var u = new td.User("tom");
u.load(function(){
	console.log(u);
	u.getUsergroups(function(groups){
		console.log(groups);
	});
});*/

/*var ug = new td.User_Usergroup({ user: "tom", usergroup: "Admins" });
ug.load(function(){
	console.log(ug);
});*/

app.use(express.static(__dirname + '/webinterface'));

app.get('/request/:name', function (req, res) {
    var name = req.params.name;
    console.log('Requested ' + name);
    res.send({
		response: "Antwort: " + name,
		logmessage: "Blabla"
	});
});

app.listen(8080);
