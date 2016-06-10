const electron = require("electron");
const app = electron.app;
const BrowserWindow = electron.BrowserWindow;
const protocol = electron.protocol;
const http = require("http");
const url = require("url");
const contentType = require("content-type");
const evilscan = require("evilscan");
const fs = require("fs");
const mime = require("mime-types");
const querystring = require("querystring");
const ip = require("ip");
const dns = require("dns");

const tDiskFakeName = "tdisk-host-fake-name";

let configWindow;
let mainWindow;

app.on('ready', function()
{
	createConfigWindow(function(configuration){
		//{ communication: "http", hostname: "localhost", port: 8080 }
		console.log("Starting main window");
		setupTDiskProtocol(configuration);
		createTDiskWindow();
	});
});

app.on('window-all-closed', function () {
	app.quit();
});

function setupTDiskProtocol(configuration){
	var handler;
	
	if(configuration.communication == "http"){
		handler = function(parsed, callback){
			parsed.hostname = configuration.hostname;
			parsed.port = configuration.port;
			
			var request = http.request(parsed, function(response){
				var str = '';

				response.on('data', function (chunk) {
					str += chunk;
				});

				response.on('end', function () {
					var content = contentType.parse(request.res.headers["content-type"]);
					callback({ mimeType: content.type, data: str });
				});
			});
			
			request.on('error', function(error){
				console.log("Problem with request: " + error.message);
			});
			
			request.end();
		};
	}

	protocol.interceptStringProtocol('http', function(request, callback){
		var parsed = url.parse(request.url);
		if(parsed.hostname == tDiskFakeName){
			handler(parsed, callback);
		}else{
			var request = http.request(parsed, function(response){
				var str = '';

				response.on('data', function (chunk) {
					str += chunk;
				});

				response.on('end', function () {
					var content = contentType.parse(request.res.headers["content-type"]);
					callback({ mimeType: content.type, data: str });
				});
			});
			
			request.on('error', function(error){
				console.log("Problem with request: " + error.message);
			});
			
			request.end();
		}
	});
}

function createTDiskWindow(){
	mainWindow = new BrowserWindow({width: 800, height: 600});
	mainWindow.setMenuBarVisibility(false);
	mainWindow.loadURL("http://"+tDiskFakeName);
	mainWindow.on('closed', function () {
		mainWindow = null;
	});
}

function createConfigWindow(finishedCallback){
	protocol.registerStringProtocol('config', function(request, callback){
		var parsed = url.parse(request.url);
		if(parsed.path.startsWith("/request")){
			var query;
			if(parsed.query instanceof Object)query = parsed.query;
			else query = querystring.parse(parsed.query);
			console.log(query);
			switch(query["type"]){
			case "find_tdisks":
				findTDisks(function(tdisks){
					callback({ data: JSON.stringify(tdisks) });
				});
				break;
			case "tdisk_selected":
				console.log("test");
				finishedCallback({
					communication: query.communication,
					hostname: query.name,
					port: query.port
				});
				callback({ data: "" });
				configWindow.close();
				break;
			default:
				callback({ data: "Unknown query " + query["type"] });
				break;
			}
		}else{
			file = __dirname + '/resources/config' + parsed.path;
			fs.readFile(file, "utf8", function(error, data){
				if(error != null)console.log(error);
				callback({ mimeType: mime.lookup(file), data: data });
			});
		}
	});

	configWindow = new BrowserWindow({width: 800, height: 600});
	configWindow.setMenuBarVisibility(false);
	configWindow.loadURL("config://cfg/index.html");
	configWindow.on('closed', function () {
		configWindow = null;
	});
}

function findTDisks(callback){
	var tdisks = [];
	var baseAddress = ip.mask(ip.address(), '255.255.255.0');
	
	var options = {
		target: baseAddress+"/24",
		port: "80,8080",
		status: "O"
	};
	 
	var scanner = new evilscan(options);
	 
	scanner.on('result',function(data) {
		dns.reverse(data.ip, function(error, host){
			if(error != null)data.name = host;
			tdisks.push({
				communication: "http",
				port: data.port,
				ip: data.ip,
				name: data.name == null ? data.ip : data.name
			});
		})
	});
	 
	scanner.on('error',function(error) {
		console.log(error);
	});
	 
	scanner.on('done',function() {
		callback(tdisks);
	});
	 
	scanner.run();
}