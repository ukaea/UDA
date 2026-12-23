---
layout: default
title: View index
parent: Architecture
nav_order: 4
permalink: /architecture/views/
---

# Architecture view index

{% for group in site.data.c4_views %}
- [{{ group.title }}](#{{ group.id }})
{% endfor %}

{% for group in site.data.c4_views %}
## {{ group.title }}
{: #{{ group.id }}}

{% for view in group.views %}
- [{{ view[1] }}]({{ '/architecture/model/' | relative_url }}#{{ view[0] }})
{% endfor %}
{% endfor %}
